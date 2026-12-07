using LlmLab.Inference;

namespace LlmLab.Tests;

/// <summary>
/// Tests des briques mathématiques (étape 4 du module 1).
/// Toutes les valeurs attendues sont calculées à la main (le calcul est en commentaire).
/// </summary>
public class MathOpsTests
{
    /// <summary>
    /// Écart toléré entre la valeur attendue et la valeur calculée.
    /// On ne compare jamais deux float avec « == » : les arrondis diffèrent au dernier chiffre.
    /// </summary>
    private const float Tolerance = 1e-5f;

    /// <summary>Vérifie que deux float sont égaux à <paramref name="tolerance"/> près.</summary>
    private static void AssertClose(float expected, float actual, float tolerance = Tolerance)
    {
        Assert.True(
            MathF.Abs(expected - actual) <= tolerance,
            $"Attendu {expected}, obtenu {actual} (tolérance {tolerance}).");
    }

    /// <summary>Vérifie deux vecteurs composante par composante.</summary>
    private static void AssertClose(float[] expected, float[] actual, float tolerance = Tolerance)
    {
        Assert.Equal(expected.Length, actual.Length);
        for (int i = 0; i < expected.Length; i++)
        {
            AssertClose(expected[i], actual[i], tolerance);
        }
    }

    // -------------------------------------------------------------------------
    // RmsNorm
    // -------------------------------------------------------------------------

    [Fact]
    public void RmsNorm_ScalesVectorToUnitRms()
    {
        // x = [3, 4] : moyenne des carrés = (9 + 16) / 2 = 12,5 ; RMS = √12,5 = 3,535534
        // sortie = x / RMS = [0,848528 ; 1,131371]
        float[] x = [3f, 4f];
        float[] weight = [1f, 1f];
        float[] output = new float[2];

        MathOps.RmsNorm(output, x, weight);

        AssertClose([0.848528f, 1.131371f], output);
    }

    [Fact]
    public void RmsNorm_AppliesWeightPerComponent()
    {
        // x = [1, -1, 1, -1] : RMS = 1, donc x normalisé = x, et sortie = weight * x.
        // (L'epsilon 1e-5 décale le résultat de ~5e-6 par unité : d'où la tolérance 1e-4.)
        float[] x = [1f, -1f, 1f, -1f];
        float[] weight = [2f, 3f, 4f, 5f];
        float[] output = new float[4];

        MathOps.RmsNorm(output, x, weight);

        AssertClose([2f, -3f, 4f, -5f], output, tolerance: 1e-4f);
    }

    [Fact]
    public void RmsNorm_ZeroVector_ReturnsZerosNotNaN()
    {
        // Sans l'epsilon, on calculerait 0 / 0 = NaN.
        float[] x = [0f, 0f, 0f];
        float[] weight = [1f, 1f, 1f];
        float[] output = [9f, 9f, 9f];

        MathOps.RmsNorm(output, x, weight);

        Assert.Equal([0f, 0f, 0f], output);
    }

    [Fact]
    public void RmsNorm_InPlace_Works()
    {
        // Le forward pass normalise parfois un tampon sur lui-même (rmsnorm(x, x, ...) dans run.c).
        float[] x = [3f, 4f];
        float[] weight = [1f, 1f];

        MathOps.RmsNorm(x, x, weight);

        AssertClose([0.848528f, 1.131371f], x);
    }

    [Fact]
    public void RmsNorm_DifferentLengths_Throws()
    {
        Assert.Throws<ArgumentException>(() => MathOps.RmsNorm(new float[2], new float[3], new float[3]));
        Assert.Throws<ArgumentException>(() => MathOps.RmsNorm(new float[3], new float[3], new float[2]));
    }

    // -------------------------------------------------------------------------
    // Softmax
    // -------------------------------------------------------------------------

    [Fact]
    public void Softmax_KnownValues()
    {
        // e^1 = 2,718282 ; e^2 = 7,389056 ; e^3 = 20,085537 ; somme = 30,192875
        // → [0,090031 ; 0,244728 ; 0,665241]
        float[] x = [1f, 2f, 3f];

        MathOps.Softmax(x);

        AssertClose([0.090031f, 0.244728f, 0.665241f], x);
    }

    [Fact]
    public void Softmax_EqualScores_GiveEqualProbabilities()
    {
        float[] x = [7f, 7f, 7f, 7f];

        MathOps.Softmax(x);

        AssertClose([0.25f, 0.25f, 0.25f, 0.25f], x);
    }

    [Fact]
    public void Softmax_SumIsOne()
    {
        float[] x = [-2.5f, 0.3f, 4.1f, 1.7f, -0.8f];

        MathOps.Softmax(x);

        AssertClose(1f, x.Sum());
        Assert.All(x, p => Assert.InRange(p, 0f, 1f));
    }

    [Fact]
    public void Softmax_LargeScores_DoNotOverflow()
    {
        // e^1000 = Infinity en float : sans la soustraction du maximum, on obtiendrait NaN.
        // Softmax ne dépend que des ÉCARTS entre scores : même résultat que [1, 2, 3].
        float[] x = [1000f, 1001f, 1002f];

        MathOps.Softmax(x);

        AssertClose([0.090031f, 0.244728f, 0.665241f], x);
    }

    [Fact]
    public void Softmax_SingleScore_GivesOne()
    {
        // Cas réel : l'attention du tout premier token (position 0) ne regarde que lui-même.
        float[] x = [-3.2f];

        MathOps.Softmax(x);

        Assert.Equal(1f, x[0]);
    }

    [Fact]
    public void Softmax_Empty_DoesNothing()
    {
        MathOps.Softmax(Span<float>.Empty);
    }

    // -------------------------------------------------------------------------
    // MatMul
    // -------------------------------------------------------------------------

    [Fact]
    public void MatMul_KnownValues()
    {
        // W (2 lignes × 3 colonnes) à plat, ligne par ligne :
        //   | 1 2 3 |   | 1 |   | 1·1 + 2·2 + 3·3 |   | 14 |
        //   | 4 5 6 | · | 2 | = | 4·1 + 5·2 + 6·3 | = | 32 |
        //               | 3 |
        float[] w = [1f, 2f, 3f, 4f, 5f, 6f];
        float[] x = [1f, 2f, 3f];
        float[] output = new float[2];

        MathOps.MatMul(output, x, w, n: 3, d: 2);

        Assert.Equal([14f, 32f], output);
    }

    [Fact]
    public void MatMul_IdentityMatrix_ReturnsInput()
    {
        float[] w =
        [
            1f, 0f, 0f,
            0f, 1f, 0f,
            0f, 0f, 1f,
        ];
        float[] x = [-1.5f, 2f, 7.25f];
        float[] output = new float[3];

        MathOps.MatMul(output, x, w, n: 3, d: 3);

        Assert.Equal(x, output);
    }

    [Fact]
    public void MatMul_WorksOnSliceOfLargerArray()
    {
        // Comme dans le modèle : plusieurs matrices dans un seul tableau, on en vise une avec Slice.
        float[] allWeights = [99f, 99f, 1f, 2f, 3f, 4f, 99f];
        float[] x = [10f, 1f];
        float[] output = new float[2];

        MathOps.MatMul(output, x, allWeights.AsSpan(2, 4), n: 2, d: 2);

        // | 1 2 | · | 10 | = | 12 |
        // | 3 4 |   |  1 |   | 34 |
        Assert.Equal([12f, 34f], output);
    }

    [Fact]
    public void MatMul_BuffersTooSmall_Throws()
    {
        Assert.Throws<ArgumentException>(() => MathOps.MatMul(new float[2], new float[3], new float[5], n: 3, d: 2));
        Assert.Throws<ArgumentException>(() => MathOps.MatMul(new float[1], new float[3], new float[6], n: 3, d: 2));
        Assert.Throws<ArgumentException>(() => MathOps.MatMul(new float[2], new float[2], new float[6], n: 3, d: 2));
    }

    // -------------------------------------------------------------------------
    // MatMulSimd (étape 7)
    // -------------------------------------------------------------------------

    [Fact]
    public void MatMulSimd_KnownValues()
    {
        // Même exemple que MatMul_KnownValues. Avec seulement 3 colonnes, tout passe
        // par la boucle « du reste » sur la plupart des processeurs.
        float[] w = [1f, 2f, 3f, 4f, 5f, 6f];
        float[] x = [1f, 2f, 3f];
        float[] output = new float[2];

        MathOps.MatMulSimd(output, x, w, n: 3, d: 2);

        Assert.Equal([14f, 32f], output);
    }

    [Fact]
    public void MatMulSimd_SmallIntegers_AreExact()
    {
        // 20 colonnes : au moins un paquet SIMD complet + un reste, quel que soit le
        // processeur (paquets de 4, 8 ou 16). Avec de petits entiers, aucun arrondi :
        // le résultat doit être exact.
        //   ligne 0 : que des 1 → somme de 1 à 20 = 210
        //   ligne 1 : 1, 2, …, 20 → somme des carrés de 1 à 20 = 2 870
        const int n = 20;
        float[] x = Enumerable.Range(1, n).Select(v => (float)v).ToArray();
        float[] w = Enumerable.Repeat(1f, n).Concat(x).ToArray();
        float[] output = new float[2];

        MathOps.MatMulSimd(output, x, w, n, d: 2);

        Assert.Equal([210f, 2870f], output);
    }

    [Theory]
    // Tailles choisies pour couvrir : moins d'un paquet, pile un ou plusieurs paquets,
    // un paquet + un reste, et les vraies tailles du modèle (64 et 172).
    [InlineData(1, 3)]
    [InlineData(7, 2)]
    [InlineData(8, 5)]
    [InlineData(9, 4)]
    [InlineData(16, 3)]
    [InlineData(64, 64)]
    [InlineData(172, 64)]
    [InlineData(64, 172)]
    public void MatMulSimd_MatchesScalarMatMul(int n, int d)
    {
        // Valeurs « quelconques » mais reproductibles, entre -1 et 1.
        var random = new XorShiftRandom(12345);
        float[] w = Enumerable.Range(0, n * d).Select(_ => random.NextSingle() * 2f - 1f).ToArray();
        float[] x = Enumerable.Range(0, n).Select(_ => random.NextSingle() * 2f - 1f).ToArray();
        float[] expected = new float[d];
        float[] actual = new float[d];

        MathOps.MatMul(expected, x, w, n, d);
        MathOps.MatMulSimd(actual, x, w, n, d);

        // Pas d'égalité stricte : l'ordre des additions diffère (voir MatMulSimd).
        AssertClose(expected, actual, tolerance: 1e-4f);
    }

    [Fact]
    public void MatMulSimd_BuffersTooSmall_Throws()
    {
        Assert.Throws<ArgumentException>(() => MathOps.MatMulSimd(new float[2], new float[3], new float[5], n: 3, d: 2));
        Assert.Throws<ArgumentException>(() => MathOps.MatMulSimd(new float[1], new float[3], new float[6], n: 3, d: 2));
        Assert.Throws<ArgumentException>(() => MathOps.MatMulSimd(new float[2], new float[2], new float[6], n: 3, d: 2));
    }

    // -------------------------------------------------------------------------
    // Silu et SwiGlu
    // -------------------------------------------------------------------------

    [Theory]
    [InlineData(0f, 0f)]             // 0 × 0,5
    [InlineData(1f, 0.731059f)]      // 1 × 1/(1 + e^-1)
    [InlineData(-1f, -0.268941f)]    // -1 × 1/(1 + e^1)
    [InlineData(20f, 20f)]           // très positif : laisse passer x
    [InlineData(-20f, 0f)]           // très négatif : presque 0
    public void Silu_KnownValues(float x, float expected)
    {
        AssertClose(expected, MathOps.Silu(x));
    }

    [Fact]
    public void SwiGlu_AppliesSiluThenMultipliesByGate()
    {
        // Silu([0, 1, -1]) = [0 ; 0,731059 ; -0,268941], multiplié par [5, 2, 3].
        float[] hidden = [0f, 1f, -1f];
        float[] gate = [5f, 2f, 3f];

        MathOps.SwiGlu(hidden, gate);

        AssertClose([0f, 1.462117f, -0.806824f], hidden);
    }

    [Fact]
    public void SwiGlu_DifferentLengths_Throws()
    {
        Assert.Throws<ArgumentException>(() => MathOps.SwiGlu(new float[2], new float[3]));
    }

    // -------------------------------------------------------------------------
    // Rope
    // -------------------------------------------------------------------------

    [Fact]
    public void Rope_PositionZero_LeavesVectorUnchanged()
    {
        // Position 0 → angle 0 → cos = 1, sin = 0 : aucune rotation.
        float[] vector = [1f, 2f, 3f, 4f];

        MathOps.Rope(vector, position: 0, headSize: 4);

        Assert.Equal([1f, 2f, 3f, 4f], vector);
    }

    [Fact]
    public void Rope_FirstPair_RotatesByPositionRadians()
    {
        // Première paire : fréquence 1, donc angle = position = 1 radian.
        // Le point (1, 0) tourne vers (cos 1, sin 1) = (0,540302 ; 0,841471).
        float[] vector = [1f, 0f];

        MathOps.Rope(vector, position: 1, headSize: 2);

        AssertClose([0.540302f, 0.841471f], vector);
    }

    [Fact]
    public void Rope_SecondPair_RotatesMoreSlowly()
    {
        // headSize 4, position 2 :
        //   paire 0 : fréquence 1/10000^(0/4) = 1    → angle 2    → (cos 2 ; sin 2)       = (-0,416147 ; 0,909297)
        //   paire 1 : fréquence 1/10000^(2/4) = 0,01 → angle 0,02 → (cos 0,02 ; sin 0,02) = ( 0,999800 ; 0,019999)
        float[] vector = [1f, 0f, 1f, 0f];

        MathOps.Rope(vector, position: 2, headSize: 4);

        AssertClose([-0.416147f, 0.909297f, 0.999800f, 0.019999f], vector);
    }

    [Fact]
    public void Rope_EveryHeadUsesTheSameFrequencies()
    {
        // Deux têtes de taille 4 bout à bout, avec le même contenu : même résultat dans chacune.
        float[] vector = [1f, 0f, 1f, 0f, 1f, 0f, 1f, 0f];

        MathOps.Rope(vector, position: 2, headSize: 4);

        Assert.Equal(vector[..4], vector[4..]);
    }

    [Fact]
    public void Rope_PreservesLength()
    {
        // Une rotation ne change pas la longueur d'un vecteur : √(3² + 4²) = 5 avant et après.
        float[] vector = [3f, 4f];

        MathOps.Rope(vector, position: 7, headSize: 2);

        AssertClose(5f, MathF.Sqrt(vector[0] * vector[0] + vector[1] * vector[1]));
    }

    [Fact]
    public void Rope_InvalidSizes_Throws()
    {
        Assert.Throws<ArgumentException>(() => MathOps.Rope(new float[4], position: 1, headSize: 3));
        Assert.Throws<ArgumentException>(() => MathOps.Rope(new float[4], position: 1, headSize: 0));
        Assert.Throws<ArgumentException>(() => MathOps.Rope(new float[3], position: 1, headSize: 2));
    }
}
