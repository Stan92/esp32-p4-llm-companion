using LlmLab.Inference;

namespace LlmLab.Tests;

public class ModelConfigTests
{
    // -------------------------------------------------------------------------
    // Test sans fichier : on fabrique un en-tête en mémoire.
    // -------------------------------------------------------------------------
    [Fact]
    public void ReadFrom_ReadsSevenIntegersInOrder()
    {
        using var stream = new MemoryStream();
        using (var writer = new BinaryWriter(stream, System.Text.Encoding.UTF8, leaveOpen: true))
        {
            foreach (int value in new[] { 64, 172, 5, 8, 4, 512, 512 })
            {
                writer.Write(value);
            }
        }

        stream.Position = 0;
        using var reader = new BinaryReader(stream);

        var config = ModelConfig.ReadFrom(reader);

        Assert.Equal(64, config.Dim);
        Assert.Equal(172, config.HiddenDim);
        Assert.Equal(5, config.LayerCount);
        Assert.Equal(8, config.HeadCount);
        Assert.Equal(4, config.KvHeadCount);
        Assert.Equal(512, config.VocabSize);
        Assert.Equal(512, config.SeqLen);
        Assert.True(config.SharedClassifier);
        Assert.Equal(8, config.HeadSize);
        Assert.Equal(32, config.KvDim);
    }

    [Fact]
    public void ReadFrom_NegativeVocabSize_MeansSeparateClassifier()
    {
        using var stream = new MemoryStream();
        using (var writer = new BinaryWriter(stream, System.Text.Encoding.UTF8, leaveOpen: true))
        {
            foreach (int value in new[] { 64, 172, 5, 8, 4, -512, 512 })
            {
                writer.Write(value);
            }
        }

        stream.Position = 0;
        using var reader = new BinaryReader(stream);

        var config = ModelConfig.ReadFrom(reader);

        Assert.Equal(512, config.VocabSize);
        Assert.False(config.SharedClassifier);
    }

    // -------------------------------------------------------------------------
    // Test sur le vrai fichier stories260K.bin (à télécharger, voir pc\README.md).
    // Les valeurs attendues sont celles annoncées dans le README de llama2.c :
    // dim 64, 5 couches, 8 têtes, 4 têtes KV, vocabulaire de 512, contexte de 512.
    // -------------------------------------------------------------------------
    [Fact]
    public void Stories260K_HasExpectedConfig()
    {
        var config = ModelConfig.ReadFromFile(TestPaths.Stories260K);

        Assert.Equal(64, config.Dim);
        Assert.Equal(5, config.LayerCount);
        Assert.Equal(8, config.HeadCount);
        Assert.Equal(4, config.KvHeadCount);
        Assert.Equal(512, config.VocabSize);
        Assert.Equal(512, config.SeqLen);
    }

    // -------------------------------------------------------------------------
    // ExpectedWeightCount — configuration fabriquée, calculée à la main
    // -------------------------------------------------------------------------
    // dim 8, hidden_dim 16, 2 couches, 2 têtes (head_size 4), 1 tête KV, vocab 10, seq_len 4
    //
    //   embeddings        10 × 8          =    80
    //   rms_att            2 × 8          =    16
    //   wq                 2 × 8 × 8      =   128
    //   wk                 2 × 8 × 4      =    64
    //   wv                 2 × 8 × 4      =    64
    //   wo                 2 × 8 × 8      =   128
    //   rms_ffn            2 × 8          =    16
    //   w1, w2, w3     3 × 2 × 8 × 16     =   768
    //   rms_final          8              =     8
    //   freq_cis      2 × (4 × 4 / 2)     =    16
    //                                       ------
    //   total (classifier partagé)        =  1 288
    //   wcls (si non partagé) 10 × 8      =  + 80  → 1 368
    // -------------------------------------------------------------------------

    private static ModelConfig SmallConfig(bool sharedClassifier) =>
        new(Dim: 8, HiddenDim: 16, LayerCount: 2, HeadCount: 2, KvHeadCount: 1,
            VocabSize: 10, SeqLen: 4, SharedClassifier: sharedClassifier);

    [Fact]
    public void ExpectedWeightCount_SharedClassifier_DoesNotCountWcls()
    {
        var config = SmallConfig(sharedClassifier: true);

        Assert.Equal(1_288, config.ExpectedWeightCount());
    }

    [Fact]
    public void ExpectedWeightCount_SeparateClassifier_AddsWcls()
    {
        var config = SmallConfig(sharedClassifier: false);

        Assert.Equal(1_368, config.ExpectedWeightCount());
    }

    // -------------------------------------------------------------------------
    // ExpectedWeightCount — vrai fichier stories260K.bin
    // -------------------------------------------------------------------------
    [Fact]
    public void Stories260K_FileSizeMatchesExpectedWeights()
    {
        var config = ModelConfig.ReadFromFile(TestPaths.Stories260K);
        long fileSize = new FileInfo(TestPaths.Stories260K).Length;

        long expectedSize = ModelConfig.HeaderSizeInBytes + config.ExpectedWeightCount() * sizeof(float);

        Assert.Equal(264_128, config.ExpectedWeightCount());
        Assert.Equal(expectedSize, fileSize);
    }
}
