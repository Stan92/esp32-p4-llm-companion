using LlmLab.Inference;

namespace LlmLab.Tests;

/// <summary>
/// Tests du générateur aléatoire et de l'échantillonneur (étape 6 du module 1).
/// </summary>
public class SamplerTests
{
    // -------------------------------------------------------------------------
    // XorShiftRandom
    // -------------------------------------------------------------------------

    [Fact]
    public void XorShiftRandom_Seed42_MatchesRunC()
    {
        // Valeurs produites par random_u32 de run.c pour la graine 42
        // (première ligne de Reference\stories260K_generation.csv).
        var random = new XorShiftRandom(42);

        Assert.Equal(1456360119u, random.NextUInt32());
        Assert.Equal(3359763283u, random.NextUInt32());
        Assert.Equal(3393612768u, random.NextUInt32());
        Assert.Equal(4054632243u, random.NextUInt32());
        Assert.Equal(3283045847u, random.NextUInt32());
    }

    [Fact]
    public void XorShiftRandom_NextSingle_UsesTop24Bits()
    {
        // Premier tirage pour la graine 42 : 1456360119 >> 8 = 5688906 ; / 2^24 = 0,3390852…
        var random = new XorShiftRandom(42);

        Assert.Equal(5688906 / 16777216.0f, random.NextSingle());
    }

    [Fact]
    public void XorShiftRandom_NextSingle_StaysInZeroOneRange()
    {
        var random = new XorShiftRandom(123);

        for (int i = 0; i < 10_000; i++)
        {
            float value = random.NextSingle();
            Assert.True(value >= 0f && value < 1f, $"Valeur hors de [0, 1[ : {value}");
        }
    }

    [Fact]
    public void XorShiftRandom_SameSeed_SameSequence()
    {
        var a = new XorShiftRandom(2026);
        var b = new XorShiftRandom(2026);

        for (int i = 0; i < 100; i++)
        {
            Assert.Equal(a.NextUInt32(), b.NextUInt32());
        }
    }

    [Fact]
    public void XorShiftRandom_ZeroSeed_Throws()
    {
        Assert.Throws<ArgumentOutOfRangeException>(() => new XorShiftRandom(0));
    }

    // -------------------------------------------------------------------------
    // ArgMax
    // -------------------------------------------------------------------------

    [Fact]
    public void ArgMax_ReturnsIndexOfLargestValue()
    {
        Assert.Equal(2, Sampler.ArgMax([0.1f, -3f, 7.5f, 2f]));
        Assert.Equal(0, Sampler.ArgMax([-1f, -3f, -7.5f]));
    }

    [Fact]
    public void ArgMax_Tie_ReturnsFirst()
    {
        Assert.Equal(1, Sampler.ArgMax([0f, 5f, 5f, 1f]));
    }

    [Fact]
    public void ArgMax_Empty_Throws()
    {
        Assert.Throws<ArgumentException>(() => Sampler.ArgMax([]));
    }

    // -------------------------------------------------------------------------
    // SampleFromDistribution
    // -------------------------------------------------------------------------

    [Theory]
    // Probabilités [0,2 ; 0,5 ; 0,3] → segments [0 ; 0,2[, [0,2 ; 0,7[, [0,7 ; 1[
    [InlineData(0.0f, 0)]
    [InlineData(0.19f, 0)]
    [InlineData(0.21f, 1)]
    [InlineData(0.69f, 1)]
    [InlineData(0.71f, 2)]
    [InlineData(0.999f, 2)]
    public void SampleFromDistribution_CoinSelectsSegment(float coin, int expected)
    {
        Assert.Equal(expected, Sampler.SampleFromDistribution([0.2f, 0.5f, 0.3f], coin));
    }

    [Fact]
    public void SampleFromDistribution_RoundingError_ReturnsLastToken()
    {
        // La somme ne fait que 0,9 : une pièce à 0,95 ne tombe dans aucun segment.
        Assert.Equal(2, Sampler.SampleFromDistribution([0.3f, 0.3f, 0.3f], coin: 0.95f));
    }

    // -------------------------------------------------------------------------
    // SampleTopP
    // -------------------------------------------------------------------------
    // Probabilités [0,05 ; 0,30 ; 0,50 ; 0,15], top-p 0,7 :
    //   seuil de pré-filtrage = (1 − 0,7) / 3 = 0,1 → le token 0 (0,05) est écarté
    //   tri décroissant : token 2 (0,50), token 1 (0,30), token 3 (0,15)
    //   cumul : 0,50 puis 0,80 > 0,7 → on garde les tokens 2 et 1, cumul = 0,80
    //   tirage : r = pièce × 0,80 ; r < 0,50 → token 2, sinon token 1
    // -------------------------------------------------------------------------

    private static readonly float[] TopPProbabilities = [0.05f, 0.30f, 0.50f, 0.15f];

    [Theory]
    [InlineData(0.0f, 2)]
    [InlineData(0.5f, 2)]     // r = 0,40
    [InlineData(0.62f, 2)]    // r = 0,496
    [InlineData(0.63f, 1)]    // r = 0,504
    [InlineData(0.999f, 1)]   // r = 0,799 : jamais les tokens 3 ou 0
    public void SampleTopP_OnlyPicksFromTheNucleus(float coin, int expected)
    {
        var buffer = new TokenProbability[TopPProbabilities.Length];

        Assert.Equal(expected, Sampler.SampleTopP(TopPProbabilities, topP: 0.7f, coin, buffer));
    }

    [Fact]
    public void SampleTopP_DominantToken_IsAlwaysChosen()
    {
        // Un token à 95 % dépasse à lui seul le seuil de 90 % : il est seul dans le groupe.
        float[] probabilities = [0.01f, 0.95f, 0.02f, 0.02f];
        var buffer = new TokenProbability[4];

        foreach (float coin in new[] { 0f, 0.3f, 0.6f, 0.999f })
        {
            Assert.Equal(1, Sampler.SampleTopP(probabilities, topP: 0.9f, coin, buffer));
        }
    }

    [Fact]
    public void SampleTopP_BufferTooSmall_Throws()
    {
        Assert.Throws<ArgumentException>(
            () => Sampler.SampleTopP(TopPProbabilities, topP: 0.7f, coin: 0.5f, new TokenProbability[3]));
    }

    // -------------------------------------------------------------------------
    // Sample
    // -------------------------------------------------------------------------

    [Fact]
    public void Sample_TemperatureZero_IsArgMaxAndLeavesLogitsUntouched()
    {
        var sampler = new Sampler(vocabSize: 4, temperature: 0f, seed: 1);
        float[] logits = [1f, 9f, -2f, 3f];

        Assert.Equal(1, sampler.Sample(logits));
        Assert.Equal([1f, 9f, -2f, 3f], logits);
    }

    [Fact]
    public void Sample_WithTemperature_TurnsLogitsIntoProbabilities()
    {
        var sampler = new Sampler(vocabSize: 3, temperature: 1f, topP: 1f, seed: 1);
        float[] logits = [1f, 2f, 3f];

        sampler.Sample(logits);

        // Effet de bord documenté : les logits sont devenus softmax([1, 2, 3]).
        Assert.Equal(0.090031f, logits[0], precision: 5);
        Assert.Equal(0.244728f, logits[1], precision: 5);
        Assert.Equal(0.665241f, logits[2], precision: 5);
    }

    [Fact]
    public void Sample_SameSeed_SameChoices()
    {
        var a = new Sampler(vocabSize: 5, temperature: 1f, topP: 0.9f, seed: 99);
        var b = new Sampler(vocabSize: 5, temperature: 1f, topP: 0.9f, seed: 99);

        for (int i = 0; i < 200; i++)
        {
            Assert.Equal(a.Sample([0.5f, 1f, 1.5f, 1.2f, 0.1f]), b.Sample([0.5f, 1f, 1.5f, 1.2f, 0.1f]));
        }
    }

    [Fact]
    public void Sample_LowTemperature_FavoursTheBestToken()
    {
        // Logits [1, 2, 3]. À température 1, le token 2 a 66,5 % des chances.
        // À température 0,1, les logits deviennent [10, 20, 30] : l'écart avec le
        // deuxième passe de 1 à 10, et le token 2 monte à 99,995 %.
        int CountBest(float temperature)
        {
            var sampler = new Sampler(vocabSize: 3, temperature, topP: 1f, seed: 7);
            int count = 0;
            for (int i = 0; i < 1000; i++)
            {
                if (sampler.Sample([1f, 2f, 3f]) == 2)
                {
                    count++;
                }
            }

            return count;
        }

        int atOne = CountBest(1.0f);
        int atLow = CountBest(0.1f);

        Assert.InRange(atOne, 600, 730);   // autour de 665 sur 1000
        Assert.InRange(atLow, 995, 1000);  // presque toujours
    }

    [Fact]
    public void Sample_WrongLogitCount_Throws()
    {
        var sampler = new Sampler(vocabSize: 4, seed: 1);

        Assert.Throws<ArgumentException>(() => sampler.Sample(new float[3]));
    }

    [Fact]
    public void Constructor_InvalidParameters_Throw()
    {
        Assert.Throws<ArgumentOutOfRangeException>(() => new Sampler(vocabSize: 0));
        Assert.Throws<ArgumentOutOfRangeException>(() => new Sampler(vocabSize: 4, temperature: -0.1f));
        Assert.Throws<ArgumentOutOfRangeException>(() => new Sampler(vocabSize: 4, temperature: float.NaN));
        Assert.Throws<ArgumentOutOfRangeException>(() => new Sampler(vocabSize: 4, topP: 1.1f));
        Assert.Throws<ArgumentOutOfRangeException>(() => new Sampler(vocabSize: 4, topP: -0.1f));
    }

    [Fact]
    public void Constructor_ZeroSeed_PicksASeedFromTheClock()
    {
        var sampler = new Sampler(vocabSize: 4, seed: 0);

        Assert.NotEqual(0ul, sampler.Seed);
    }
}
