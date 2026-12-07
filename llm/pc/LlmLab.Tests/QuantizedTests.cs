using LlmLab.Inference;

namespace LlmLab.Tests;

public class QuantizedOpsTests
{
    [Fact]
    public void Quantize_ScalesEachGroupByItsLargestMagnitude()
    {
        var tensor = new QuantizedTensor(new sbyte[8], new float[2]);

        // Deux groupes de 4 : maximum 0,5 pour le premier, 2 pour le second.
        QuantizedOps.Quantize(tensor, [0.5f, -0.25f, 0.1f, 0f, -2f, 1f, 0.5f, 2f], count: 8, groupSize: 4);

        Assert.Equal(new sbyte[] { 127, -64, 25, 0, -127, 64, 32, 127 }, tensor.Values);
        Assert.Equal(0.5f / 127f, tensor.Scales[0]);
        Assert.Equal(2f / 127f, tensor.Scales[1]);
    }

    [Fact]
    public void Quantize_RoundsHalfAwayFromZero_LikeCRound()
    {
        var tensor = new QuantizedTensor(new sbyte[4], new float[1]);

        // Maximum 127 : l'échelle vaut 1, les entiers sont les valeurs arrondies.
        QuantizedOps.Quantize(tensor, [127f, 2.5f, -2.5f, 0.4f], count: 4, groupSize: 4);

        Assert.Equal(new sbyte[] { 127, 3, -3, 0 }, tensor.Values);
    }

    [Fact]
    public void Dequantize_MultipliesEachValueByItsGroupScale()
    {
        var tensor = new QuantizedTensor([127, -64, 10, 0], [0.5f, 2f]);
        var output = new float[4];

        QuantizedOps.Dequantize(output, tensor, groupSize: 2);

        Assert.Equal([63.5f, -32f, 20f, 0f], output);
    }

    [Fact]
    public void QuantizeThenDequantize_StaysCloseToTheOriginal()
    {
        float[] original = [0.31f, -0.87f, 0.05f, 0.44f, -0.12f, 0.99f, -0.63f, 0.2f];
        var tensor = new QuantizedTensor(new sbyte[8], new float[1]);
        var restored = new float[8];

        QuantizedOps.Quantize(tensor, original, count: 8, groupSize: 8);
        QuantizedOps.Dequantize(restored, tensor, groupSize: 8);

        // Erreur maximale : une demi-marche, soit (0,99 / 127) / 2.
        for (int i = 0; i < original.Length; i++)
        {
            Assert.InRange(restored[i] - original[i], -0.004f, 0.004f);
        }
    }

    [Fact]
    public void MatMul_SumsIntegerProductsThenAppliesBothScales()
    {
        var x = new QuantizedTensor([1, 2, 3, 4], [0.5f]);
        var w = new QuantizedTensor([1, 0, -1, 2, 3, 3, 3, 3], [2f, 0.1f]);   // 2 lignes de 4
        var output = new float[2];

        QuantizedOps.MatMul(output, x, w, n: 4, d: 2, groupSize: 4);

        Assert.Equal(6f, output[0]);            // (1 + 0 - 3 + 8) × 2 × 0,5
        Assert.Equal(1.5f, output[1], 5);       // (3 + 6 + 9 + 12) × 0,1 × 0,5
    }

    [Fact]
    public void MatMul_SeveralGroupsPerRow_UsesTheScaleOfEachGroup()
    {
        var x = new QuantizedTensor([1, 1, 2, 2], [1f, 10f]);       // groupes de 2
        var w = new QuantizedTensor([1, 1, 1, 1], [3f, 5f]);        // 1 ligne de 4
        var output = new float[1];

        QuantizedOps.MatMul(output, x, w, n: 4, d: 1, groupSize: 2);

        Assert.Equal(206f, output[0]);          // (1+1)×3×1 + (2+2)×5×10
    }

    [Fact]
    public void MatMul_RowLengthNotMultipleOfGroupSize_Throws()
    {
        var x = new QuantizedTensor(new sbyte[6], new float[2]);
        var w = new QuantizedTensor(new sbyte[6], new float[2]);

        Assert.Throws<ArgumentException>(() => QuantizedOps.MatMul(new float[1], x, w, n: 6, d: 1, groupSize: 4));
    }
}

public class QuantizedTransformerTests
{
    /// <summary>Écrit un minuscule modèle int8 (poids pseudo-aléatoires) et renvoie son chemin.</summary>
    private static string WriteTinyModel(int groupSize = 4, int hiddenDim = 8, uint magic = QuantizedTransformer.Magic)
    {
        const int dim = 8, layers = 1, heads = 2, vocab = 8, seqLen = 4;
        string path = Path.Combine(Path.GetTempPath(), "llmlab-q8-" + Guid.NewGuid().ToString("N") + ".bin");
        var random = new Random(3);

        using var writer = new BinaryWriter(File.Create(path));
        writer.Write(magic);
        writer.Write(2);                          // version
        foreach (int value in new[] { dim, hiddenDim, layers, heads, heads, vocab, seqLen })
        {
            writer.Write(value);
        }

        writer.Write((byte)1);                    // classifier partagé
        writer.Write(groupSize);
        writer.Write(new byte[QuantizedTransformer.HeaderSizeInBytes - (int)writer.BaseStream.Position]);

        for (int i = 0; i < (2 * layers + 1) * dim; i++)
        {
            writer.Write(1.0f);                   // normalisations
        }

        // Table d'embeddings, wq, wk, wv, wo, w1, w2, w3.
        foreach (int size in new[] { vocab * dim, dim * dim, dim * dim, dim * dim, dim * dim,
                                     dim * hiddenDim, hiddenDim * dim, dim * hiddenDim })
        {
            for (int i = 0; i < size; i++)
            {
                writer.Write((sbyte)random.Next(-127, 128));
            }

            for (int i = 0; i < size / groupSize; i++)
            {
                writer.Write(0.01f);
            }
        }

        return path;
    }

    [Fact]
    public void Load_ReadsConfigAndGroupSize_AndForwardReturnsFiniteLogits()
    {
        string path = WriteTinyModel();
        try
        {
            Assert.True(QuantizedTransformer.IsQuantizedFile(path));
            QuantizedTransformer model = QuantizedTransformer.Load(path);

            Assert.Equal(8, model.Config.Dim);
            Assert.Equal(4, model.Config.SeqLen);
            Assert.True(model.Config.SharedClassifier);
            Assert.Equal(4, model.GroupSize);

            float[] first = (float[])model.Forward(token: 1, position: 0).Clone();
            float[] second = model.Forward(token: 5, position: 1);

            Assert.Equal(8, first.Length);
            Assert.All(first, value => Assert.True(float.IsFinite(value)));
            Assert.NotEqual(first, second);
        }
        finally
        {
            File.Delete(path);
        }
    }

    [Fact]
    public void Forward_PositionOutOfOrder_Throws()
    {
        string path = WriteTinyModel();
        try
        {
            QuantizedTransformer model = QuantizedTransformer.Load(path);
            Assert.Throws<ArgumentOutOfRangeException>(() => model.Forward(token: 1, position: 2));
            Assert.Throws<ArgumentOutOfRangeException>(() => model.Forward(token: 99, position: 0));
        }
        finally
        {
            File.Delete(path);
        }
    }

    [Fact]
    public void Load_HiddenDimNotMultipleOfGroupSize_Throws()
    {
        // Le piège de runq.c : hidden_dim = 6 avec des groupes de 4.
        string path = WriteTinyModel(groupSize: 4, hiddenDim: 6);
        try
        {
            Assert.Throws<InvalidDataException>(() => QuantizedTransformer.Load(path));
        }
        finally
        {
            File.Delete(path);
        }
    }

    [Fact]
    public void Load_WithoutMagicNumber_Throws()
    {
        string path = WriteTinyModel(magic: 12345);
        try
        {
            Assert.False(QuantizedTransformer.IsQuantizedFile(path));
            Assert.Throws<InvalidDataException>(() => QuantizedTransformer.Load(path));
        }
        finally
        {
            File.Delete(path);
        }
    }

    [Fact]
    public void ModelLoader_PicksTheEngineFromTheFileFormat()
    {
        string path = WriteTinyModel();
        try
        {
            Assert.IsType<QuantizedTransformer>(ModelLoader.Load(path));
            Assert.IsType<Transformer>(ModelLoader.Load(TestPaths.Stories260K));
        }
        finally
        {
            File.Delete(path);
        }
    }
}
