using LlmLab.Inference;

namespace LlmLab.Tests;

/// <summary>
/// Tests de la découpe des poids (étape 5 du module 1).
/// </summary>
/// <remarks>
/// Astuce : on fabrique un tableau où chaque case contient SON PROPRE INDICE
/// (data[i] = i). La première valeur d'une fenêtre donne alors directement l'offset
/// où elle commence, et on le compare à l'offset calculé à la main.
/// </remarks>
public class TransformerWeightsTests
{
    // -------------------------------------------------------------------------
    // Même petite configuration que ModelConfigTests :
    // dim 8, hidden_dim 16, 2 couches, 2 têtes (head_size 4), 1 tête KV (kv_dim 4),
    // vocab 10, seq_len 4.
    //
    //   groupe        taille                     début    début couche 1
    //   embeddings    10 × 8          =   80        0
    //   rms_att        2 × 8          =   16       80        88
    //   wq             2 × 8 × 8      =  128       96       160
    //   wk             2 × 4 × 8      =   64      224       256
    //   wv             2 × 4 × 8      =   64      288       320
    //   wo             2 × 8 × 8      =  128      352       416
    //   rms_ffn        2 × 8          =   16      480       488
    //   w1             2 × 16 × 8     =  256      496       624
    //   w2             2 × 8 × 16     =  256      752       880
    //   w3             2 × 16 × 8     =  256     1008      1136
    //   rms_final      8              =    8     1264
    //   freq_cis       2 × (4 × 4/2)  =   16     1272   (ignoré)
    //   wcls          10 × 8          =   80     1288   (seulement si non partagé)
    // -------------------------------------------------------------------------

    private static ModelConfig SmallConfig(bool sharedClassifier) =>
        new(Dim: 8, HiddenDim: 16, LayerCount: 2, HeadCount: 2, KvHeadCount: 1,
            VocabSize: 10, SeqLen: 4, SharedClassifier: sharedClassifier);

    /// <summary>Poids factices : la case i contient la valeur i.</summary>
    private static TransformerWeights IndexedWeights(ModelConfig config)
    {
        var data = new float[config.ExpectedWeightCount()];
        for (int i = 0; i < data.Length; i++)
        {
            data[i] = i;
        }

        return new TransformerWeights(config, data);
    }

    [Fact]
    public void TokenEmbedding_ReturnsRowOfTheToken()
    {
        var weights = IndexedWeights(SmallConfig(sharedClassifier: true));

        // Token 3 : ligne 3 de la table, soit les cases 3 × 8 = 24 à 31.
        ReadOnlySpan<float> row = weights.TokenEmbedding(3);

        Assert.Equal(8, row.Length);
        Assert.Equal(24f, row[0]);
        Assert.Equal(31f, row[7]);
    }

    [Fact]
    public void PerLayerWeights_StartAtExpectedOffsets_Layer0()
    {
        var weights = IndexedWeights(SmallConfig(sharedClassifier: true));

        Assert.Equal(80f, weights.RmsAttWeight(0)[0]);
        Assert.Equal(96f, weights.Wq(0)[0]);
        Assert.Equal(224f, weights.Wk(0)[0]);
        Assert.Equal(288f, weights.Wv(0)[0]);
        Assert.Equal(352f, weights.Wo(0)[0]);
        Assert.Equal(480f, weights.RmsFfnWeight(0)[0]);
        Assert.Equal(496f, weights.W1(0)[0]);
        Assert.Equal(752f, weights.W2(0)[0]);
        Assert.Equal(1008f, weights.W3(0)[0]);
    }

    [Fact]
    public void PerLayerWeights_StartAtExpectedOffsets_Layer1()
    {
        var weights = IndexedWeights(SmallConfig(sharedClassifier: true));

        Assert.Equal(88f, weights.RmsAttWeight(1)[0]);
        Assert.Equal(160f, weights.Wq(1)[0]);
        Assert.Equal(256f, weights.Wk(1)[0]);
        Assert.Equal(320f, weights.Wv(1)[0]);
        Assert.Equal(416f, weights.Wo(1)[0]);
        Assert.Equal(488f, weights.RmsFfnWeight(1)[0]);
        Assert.Equal(624f, weights.W1(1)[0]);
        Assert.Equal(880f, weights.W2(1)[0]);
        Assert.Equal(1136f, weights.W3(1)[0]);
    }

    [Fact]
    public void Weights_HaveExpectedLengths()
    {
        var weights = IndexedWeights(SmallConfig(sharedClassifier: true));

        Assert.Equal(8, weights.RmsAttWeight(0).Length);
        Assert.Equal(64, weights.Wq(0).Length);     // 8 × 8
        Assert.Equal(32, weights.Wk(0).Length);     // 4 × 8
        Assert.Equal(32, weights.Wv(0).Length);     // 4 × 8
        Assert.Equal(64, weights.Wo(0).Length);     // 8 × 8
        Assert.Equal(8, weights.RmsFfnWeight(0).Length);
        Assert.Equal(128, weights.W1(0).Length);    // 16 × 8
        Assert.Equal(128, weights.W2(0).Length);    // 8 × 16
        Assert.Equal(128, weights.W3(0).Length);    // 16 × 8
        Assert.Equal(8, weights.RmsFinalWeight.Length);
        Assert.Equal(80, weights.Wcls.Length);      // 10 × 8
    }

    [Fact]
    public void RmsFinalWeight_StartsAfterW3()
    {
        var weights = IndexedWeights(SmallConfig(sharedClassifier: true));

        Assert.Equal(1264f, weights.RmsFinalWeight[0]);
    }

    [Fact]
    public void Wcls_SharedClassifier_IsTheEmbeddingTable()
    {
        var weights = IndexedWeights(SmallConfig(sharedClassifier: true));

        Assert.Equal(1288, weights.Count);
        Assert.Equal(0f, weights.Wcls[0]);
    }

    [Fact]
    public void Wcls_SeparateClassifier_IsAtTheEndOfTheFile()
    {
        var weights = IndexedWeights(SmallConfig(sharedClassifier: false));

        // Après rms_final (1264 à 1271) et les deux tables RoPE ignorées (1272 à 1287).
        Assert.Equal(1368, weights.Count);
        Assert.Equal(1288f, weights.Wcls[0]);
        Assert.Equal(1367f, weights.Wcls[^1]);
    }

    [Fact]
    public void Constructor_WrongWeightCount_Throws()
    {
        var config = SmallConfig(sharedClassifier: true);

        Assert.Throws<InvalidDataException>(() => new TransformerWeights(config, new float[1287]));
        Assert.Throws<InvalidDataException>(() => new TransformerWeights(config, new float[1289]));
    }

    [Fact]
    public void Accessors_OutOfRange_Throw()
    {
        var weights = IndexedWeights(SmallConfig(sharedClassifier: true));

        Assert.Throws<ArgumentOutOfRangeException>(() => weights.Wq(2));
        Assert.Throws<ArgumentOutOfRangeException>(() => weights.Wq(-1));
        Assert.Throws<ArgumentOutOfRangeException>(() => weights.TokenEmbedding(10));
        Assert.Throws<ArgumentOutOfRangeException>(() => weights.TokenEmbedding(-1));
    }

    [Fact]
    public void Load_Stories260K_ReadsAllWeights()
    {
        var config = ModelConfig.ReadFromFile(TestPaths.Stories260K);

        var weights = TransformerWeights.Load(TestPaths.Stories260K, config);

        Assert.Equal(264_128, weights.Count);
    }

    [Fact]
    public void Load_TruncatedFile_Throws()
    {
        // On recopie le vrai modèle en retirant les 400 derniers octets (100 float).
        byte[] bytes = File.ReadAllBytes(TestPaths.Stories260K);
        string path = Path.Combine(Path.GetTempPath(), $"llmlab-truncated-{Guid.NewGuid():N}.bin");
        File.WriteAllBytes(path, bytes[..^400]);

        try
        {
            var config = ModelConfig.ReadFromFile(path);

            Assert.Throws<InvalidDataException>(() => TransformerWeights.Load(path, config));
        }
        finally
        {
            File.Delete(path);
        }
    }
}
