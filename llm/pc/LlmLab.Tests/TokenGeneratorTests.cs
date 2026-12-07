using System.Globalization;
using LlmLab.Inference;
using LlmLab.Tokenizer;

namespace LlmLab.Tests;

/// <summary>
/// Tests de la boucle de génération (étape 6 du module 1).
/// </summary>
/// <remarks>
/// Le test central compare les tokens générés à ceux du VRAI <c>run.c</c>, pour
/// plusieurs réglages, enregistrés dans <c>Reference\stories260K_generation.csv</c>
/// par <c>pc\tools\reference-logits</c>.
/// </remarks>
public class TokenGeneratorTests
{
    /// <summary>BOS, " Once", " upon", " a", " time".</summary>
    private static readonly int[] OnceUponATime = [1, 403, 407, 261, 378];

    private static TokenGenerator CreateGenerator(float temperature, float topP = 0.9f, ulong seed = 1)
    {
        var transformer = Transformer.Load(TestPaths.Stories260K);
        var sampler = new Sampler(transformer.Config.VocabSize, temperature, topP, seed);
        return new TokenGenerator(transformer, sampler);
    }

    // -------------------------------------------------------------------------
    // Le test central : mêmes tokens que run.c
    // -------------------------------------------------------------------------

    /// <summary>
    /// Les cas du fichier de référence : lignes
    /// <c>gen;température;top-p;graine;pas;token;token;…</c>.
    /// </summary>
    public static TheoryData<float, float, ulong, int, int[]> ReferenceCases()
    {
        var cases = new TheoryData<float, float, ulong, int, int[]>();
        foreach (string line in File.ReadLines(TestPaths.Stories260KReferenceGeneration))
        {
            string[] fields = line.Split(';');
            if (fields[0] != "gen")
            {
                continue;   // la ligne « rng » est vérifiée dans SamplerTests
            }

            cases.Add(
                float.Parse(fields[1], CultureInfo.InvariantCulture),
                float.Parse(fields[2], CultureInfo.InvariantCulture),
                ulong.Parse(fields[3], CultureInfo.InvariantCulture),
                int.Parse(fields[4], CultureInfo.InvariantCulture),
                fields.Skip(5).Select(f => int.Parse(f, CultureInfo.InvariantCulture)).ToArray());
        }

        return cases;
    }

    [Theory]
    [MemberData(nameof(ReferenceCases))]
    public void Generate_MatchesRunCTokens(float temperature, float topP, ulong seed, int steps, int[] expectedTokens)
    {
        var generator = CreateGenerator(temperature, topP, seed);

        int[] tokens = generator.Generate(OnceUponATime, steps).ToArray();

        Assert.Equal(expectedTokens, tokens);
    }

    [Fact]
    public void ReferenceFile_ContainsTheFiveCases()
    {
        // Garde-fou : si le fichier était vide, le test ci-dessus passerait sans rien vérifier.
        Assert.Equal(5, ReferenceCases().Count);
    }

    // -------------------------------------------------------------------------
    // Comportement général
    // -------------------------------------------------------------------------

    [Fact]
    public void Generate_StartsWithThePromptTokensWithoutBos()
    {
        var generator = CreateGenerator(temperature: 0f);

        int[] tokens = generator.Generate(OnceUponATime, maxSteps: 10).ToArray();

        Assert.Equal([403, 407, 261, 378], tokens.Take(4));
    }

    [Fact]
    public void Generate_ProducesOneTokenPerStep()
    {
        var generator = CreateGenerator(temperature: 0f);

        Assert.Equal(10, generator.Generate(OnceUponATime, maxSteps: 10).Count());
    }

    [Fact]
    public void Generate_ArgMax_IsReproducible()
    {
        var generator = CreateGenerator(temperature: 0f);

        int[] first = generator.Generate(OnceUponATime, maxSteps: 40).ToArray();
        int[] second = generator.Generate(OnceUponATime, maxSteps: 40).ToArray();

        Assert.Equal(first, second);
    }

    [Fact]
    public void Generate_ArgMax_WritesAReadableStory()
    {
        // 12 pas à température 0 : les 4 tokens du texte de départ, puis 8 tokens choisis.
        var tokenizer = BpeTokenizer.Load(TestPaths.Tok512, vocabSize: 512);
        var generator = CreateGenerator(temperature: 0f);

        IEnumerable<int> tokens = generator.Generate(OnceUponATime, maxSteps: 12);
        string text = tokenizer.Decode(new[] { 1 }.Concat(tokens));

        Assert.Equal("Once upon a time, there was a little girl", text);
    }

    [Fact]
    public void Generate_NeverExceedsTheContext()
    {
        // maxSteps = 0 → jusqu'au bout du contexte (512), sauf si l'histoire finit avant (BOS).
        var generator = CreateGenerator(temperature: 1f, topP: 0.9f, seed: 7);

        int[] tokens = generator.Generate(OnceUponATime).ToArray();

        Assert.InRange(tokens.Length, 5, 512);
        Assert.DoesNotContain(TokenGenerator.BosToken, tokens);
    }

    [Fact]
    public void Generate_EmptyPrompt_ThrowsImmediately()
    {
        var generator = CreateGenerator(temperature: 0f);

        // Sans foreach : l'exception doit être levée dès l'appel.
        Assert.Throws<ArgumentException>(() => generator.Generate([]));
        Assert.Throws<ArgumentOutOfRangeException>(() => generator.Generate(OnceUponATime, maxSteps: -1));
    }

    [Fact]
    public void Constructor_VocabSizeMismatch_Throws()
    {
        var transformer = Transformer.Load(TestPaths.Stories260K);
        var sampler = new Sampler(vocabSize: 100, seed: 1);

        Assert.Throws<ArgumentException>(() => new TokenGenerator(transformer, sampler));
    }
}
