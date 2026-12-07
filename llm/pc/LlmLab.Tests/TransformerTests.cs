using System.Globalization;
using LlmLab.Inference;

namespace LlmLab.Tests;

/// <summary>
/// Tests du forward pass (étape 5 du module 1).
/// </summary>
/// <remarks>
/// Le test central compare nos logits à ceux du VRAI <c>run.c</c>, enregistrés dans
/// <c>Reference\stories260K_logits.csv</c> par <c>pc\tools\reference-logits</c>.
/// C'est le critère de réussite du module : « logits identiques à 1e-4 près ».
/// </remarks>
public class TransformerTests
{
    /// <summary>Écart maximal toléré avec run.c (critère du module 1).</summary>
    private const float Tolerance = 1e-4f;

    /// <summary>Une ligne du fichier de référence.</summary>
    private sealed record ReferenceStep(int Position, int Token, float[] Logits);

    /// <summary>
    /// Lit le fichier de référence : une ligne par position,
    /// <c>position;token;logit0;logit1;…</c>.
    /// </summary>
    private static List<ReferenceStep> LoadReference()
    {
        var steps = new List<ReferenceStep>();
        foreach (string line in File.ReadLines(TestPaths.Stories260KReferenceLogits))
        {
            if (string.IsNullOrWhiteSpace(line))
            {
                continue;
            }

            string[] fields = line.Split(';');

            // InvariantCulture : le fichier écrit « 8.4043417 » avec un POINT.
            // Sans cela, un Windows en français attendrait une virgule.
            float[] logits = fields
                .Skip(2)
                .Select(f => float.Parse(f, CultureInfo.InvariantCulture))
                .ToArray();

            steps.Add(new ReferenceStep(
                int.Parse(fields[0], CultureInfo.InvariantCulture),
                int.Parse(fields[1], CultureInfo.InvariantCulture),
                logits));
        }

        return steps;
    }

    /// <summary>Indice de la plus grande valeur : le token que le modèle juge le plus probable.</summary>
    private static int ArgMax(float[] values)
    {
        int best = 0;
        for (int i = 1; i < values.Length; i++)
        {
            if (values[i] > values[best])
            {
                best = i;
            }
        }

        return best;
    }

    // -------------------------------------------------------------------------
    // Le test central : mêmes logits que run.c
    // -------------------------------------------------------------------------

    [Fact]
    public void Forward_MatchesRunCLogits_ForOnceUponATime()
    {
        var reference = LoadReference();
        var transformer = Transformer.Load(TestPaths.Stories260K);

        // Le fichier doit contenir BOS, " Once", " upon", " a", " time".
        Assert.Equal([1, 403, 407, 261, 378], reference.Select(s => s.Token));

        foreach (var step in reference)
        {
            float[] logits = transformer.Forward(step.Token, step.Position);

            Assert.Equal(step.Logits.Length, logits.Length);

            // Les 512 logits de la position, un par un.
            float maxDifference = 0f;
            for (int i = 0; i < logits.Length; i++)
            {
                maxDifference = MathF.Max(maxDifference, MathF.Abs(logits[i] - step.Logits[i]));
            }

            Assert.True(
                maxDifference <= Tolerance,
                $"Position {step.Position} : écart maximal {maxDifference} avec run.c (tolérance {Tolerance}).");

            // Conséquence directe : le token préféré est le même que celui de run.c.
            Assert.Equal(ArgMax(step.Logits), ArgMax(logits));
        }
    }

    [Fact]
    public void Forward_Simd_StaysWithinToleranceOfRunC()
    {
        // Étape 7 : la version SIMD n'additionne pas dans le même ordre, donc ses logits
        // ne sont pas identiques au bit près. Ils doivent rester dans la tolérance du
        // module (1e-4) par rapport à run.c.
        var reference = LoadReference();
        var transformer = Transformer.Load(TestPaths.Stories260K, MatMulKind.Simd);

        Assert.Equal(MatMulKind.Simd, transformer.MatMulKind);

        foreach (var step in reference)
        {
            float[] logits = transformer.Forward(step.Token, step.Position);

            float maxDifference = 0f;
            for (int i = 0; i < logits.Length; i++)
            {
                maxDifference = MathF.Max(maxDifference, MathF.Abs(logits[i] - step.Logits[i]));
            }

            Assert.True(
                maxDifference <= Tolerance,
                $"Position {step.Position} : écart maximal {maxDifference} avec run.c (tolérance {Tolerance}).");
        }
    }

    [Fact]
    public void Load_DefaultMatMul_IsScalar()
    {
        // La version par défaut doit rester la référence, identique à run.c.
        Assert.Equal(MatMulKind.Scalar, Transformer.Load(TestPaths.Stories260K).MatMulKind);
    }

    // -------------------------------------------------------------------------
    // Comportement général
    // -------------------------------------------------------------------------

    [Fact]
    public void Load_ReadsConfig()
    {
        var transformer = Transformer.Load(TestPaths.Stories260K);

        Assert.Equal(64, transformer.Config.Dim);
        Assert.Equal(512, transformer.Config.VocabSize);
    }

    [Fact]
    public void Forward_ReturnsOneFiniteLogitPerToken()
    {
        var transformer = Transformer.Load(TestPaths.Stories260K);

        float[] logits = transformer.Forward(token: 1, position: 0);

        Assert.Equal(512, logits.Length);
        Assert.All(logits, l => Assert.True(float.IsFinite(l)));
    }

    [Fact]
    public void Forward_SameSequenceTwice_GivesSameLogits()
    {
        // Le calcul n'a rien d'aléatoire : le hasard n'arrivera qu'à l'échantillonnage (étape 6).
        // Repartir de la position 0 doit donner exactement le même résultat, sans
        // « souvenir » de la première séquence dans le cache KV.
        var transformer = Transformer.Load(TestPaths.Stories260K);
        int[] tokens = [1, 403, 407];

        float[] first = [];
        foreach (var (token, position) in tokens.Select((t, p) => (t, p)))
        {
            first = (float[])transformer.Forward(token, position).Clone();
        }

        float[] second = [];
        foreach (var (token, position) in tokens.Select((t, p) => (t, p)))
        {
            second = (float[])transformer.Forward(token, position).Clone();
        }

        Assert.Equal(first, second);
    }

    [Fact]
    public void Forward_PreviousTokensChangeTheResult()
    {
        // Preuve que l'attention et le cache KV fonctionnent : le même token (" a"),
        // à la même position, donne d'autres logits si le token précédent change.
        var transformer = Transformer.Load(TestPaths.Stories260K);

        transformer.Forward(token: 1, position: 0);
        transformer.Forward(token: 403, position: 1);          // " Once"
        float[] afterOnce = (float[])transformer.Forward(token: 261, position: 2).Clone();

        transformer.Forward(token: 1, position: 0);
        transformer.Forward(token: 407, position: 1);          // " upon"
        float[] afterUpon = (float[])transformer.Forward(token: 261, position: 2).Clone();

        Assert.NotEqual(afterOnce, afterUpon);
    }

    [Fact]
    public void Forward_InvalidToken_Throws()
    {
        var transformer = Transformer.Load(TestPaths.Stories260K);

        Assert.Throws<ArgumentOutOfRangeException>(() => transformer.Forward(token: 512, position: 0));
        Assert.Throws<ArgumentOutOfRangeException>(() => transformer.Forward(token: -1, position: 0));
    }

    [Fact]
    public void Forward_PositionOutOfContext_Throws()
    {
        var transformer = Transformer.Load(TestPaths.Stories260K);

        Assert.Throws<ArgumentOutOfRangeException>(() => transformer.Forward(token: 1, position: 512));
        Assert.Throws<ArgumentOutOfRangeException>(() => transformer.Forward(token: 1, position: -1));
    }

    [Fact]
    public void Forward_SkippedPosition_Throws()
    {
        // Passer directement à la position 2 ferait lire à l'attention des cases
        // du cache KV jamais calculées (positions 0 et 1).
        var transformer = Transformer.Load(TestPaths.Stories260K);

        Assert.Throws<ArgumentOutOfRangeException>(() => transformer.Forward(token: 1, position: 2));

        // Dans l'ordre, tout va bien.
        transformer.Forward(token: 1, position: 0);
        transformer.Forward(token: 403, position: 1);
        transformer.Forward(token: 407, position: 2);
    }
}
