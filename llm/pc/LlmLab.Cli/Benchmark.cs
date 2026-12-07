using System.Diagnostics;
using System.Numerics;
using LlmLab.Inference;

namespace LlmLab.Cli;

/// <summary>
/// Banc de mesure de la vitesse du modèle (étape 7 du module 1) :
/// compare <see cref="MatMulKind.Scalar"/> et <see cref="MatMulKind.Simd"/>.
/// </summary>
/// <remarks>
/// <para>Règles suivies pour que la mesure veuille dire quelque chose :</para>
/// <list type="bullet">
/// <item><b>Compiler en Release</b> (<c>dotnet run -c Release</c>). En Debug, le
/// compilateur n'optimise pas : les chiffres ne représentent rien.</item>
/// <item><b>Un tour de chauffe</b> avant de mesurer. .NET compile chaque méthode en
/// code machine à son premier appel (compilation « JIT »), puis la recompile mieux
/// quand elle sert souvent. Le premier passage est donc toujours plus lent.</item>
/// <item><b>Plusieurs répétitions</b>, et on garde la MEILLEURE : les autres ont été
/// ralenties par ce qui tourne à côté (antivirus, navigateur…). La médiane indique
/// si les mesures sont stables.</item>
/// <item><b>Un travail identique</b> pour les deux versions : mêmes positions, sans
/// hasard (argmax).</item>
/// </list>
/// </remarks>
internal static class Benchmark
{
    /// <summary>Nombre de positions du « contexte court ».</summary>
    private const int ShortContext = 64;

    /// <summary>Résultat d'une version de MatMul.</summary>
    private sealed record Measure(MatMulKind Kind, double ShortTokensPerSecond, double FullTokensPerSecond,
                                  double MedianFullTokensPerSecond, int[] Tokens);

    /// <summary>Lance le banc de mesure et affiche le tableau des résultats.</summary>
    /// <param name="modelPath">Fichier modèle.</param>
    /// <param name="repetitions">Nombre de passages mesurés par version (au moins 1).</param>
    public static void Run(string modelPath, int repetitions)
    {
        Console.WriteLine();
        Console.WriteLine("Banc de mesure");
#if DEBUG
        Console.WriteLine("  ATTENTION : compilé en Debug, les chiffres ne sont pas représentatifs.");
        Console.WriteLine("  Relance avec : dotnet run -c Release --project LlmLab.Cli -- -b 5");
#endif
        Console.WriteLine($"  SIMD accéléré par le processeur : {(Vector.IsHardwareAccelerated ? "oui" : "non")}");
        Console.WriteLine($"  float par registre SIMD         : {Vector<float>.Count}");
        Console.WriteLine($"  répétitions                     : {repetitions}");
        Console.WriteLine();

        Measure scalar = MeasureKind(modelPath, MatMulKind.Scalar, repetitions);
        Measure simd = MeasureKind(modelPath, MatMulKind.Simd, repetitions);

        Console.WriteLine($"  {"MatMul",-8} {"contexte court (" + ShortContext + ")",24} {"contexte entier",20} {"médiane",14}");
        foreach (Measure m in new[] { scalar, simd })
        {
            Console.WriteLine($"  {m.Kind,-8} {m.ShortTokensPerSecond,17:N0} tok/s {m.FullTokensPerSecond,14:N0} tok/s {m.MedianFullTokensPerSecond,8:N0} tok/s");
        }

        Console.WriteLine();
        Console.WriteLine($"  Gain du SIMD, contexte court  : × {simd.ShortTokensPerSecond / scalar.ShortTokensPerSecond:F2}");
        Console.WriteLine($"  Gain du SIMD, contexte entier : × {simd.FullTokensPerSecond / scalar.FullTokensPerSecond:F2}");

        // Les deux versions n'additionnent pas dans le même ordre : les logits
        // diffèrent au dernier chiffre. Cela change-t-il les tokens choisis ?
        int same = 0;
        while (same < scalar.Tokens.Length && scalar.Tokens[same] == simd.Tokens[same])
        {
            same++;
        }

        Console.WriteLine(same == scalar.Tokens.Length
            ? $"  Tokens choisis (argmax)       : identiques sur les {same} positions"
            : $"  Tokens choisis (argmax)       : identiques jusqu'à la position {same}, différents ensuite");
    }

    /// <summary>Mesure une version de MatMul.</summary>
    private static Measure MeasureKind(string modelPath, MatMulKind kind, int repetitions)
    {
        var transformer = Transformer.Load(modelPath, kind);
        int seqLen = transformer.Config.SeqLen;
        int shortLength = Math.Min(ShortContext, seqLen);

        // Tours de chauffe (non mesurés) : laissent le JIT finir son travail.
        int[] tokens = [];
        for (int i = 0; i < 3; i++)
        {
            tokens = RunOnce(transformer, out _);
        }

        var shortSeconds = new List<double>();
        var fullSeconds = new List<double>();
        for (int i = 0; i < repetitions; i++)
        {
            long start = Stopwatch.GetTimestamp();
            RunOnce(transformer, out long shortTimestamp);
            long end = Stopwatch.GetTimestamp();

            shortSeconds.Add(Stopwatch.GetElapsedTime(start, shortTimestamp).TotalSeconds);
            fullSeconds.Add(Stopwatch.GetElapsedTime(start, end).TotalSeconds);
        }

        fullSeconds.Sort();
        double median = fullSeconds[fullSeconds.Count / 2];

        return new Measure(
            kind,
            ShortTokensPerSecond: shortLength / shortSeconds.Min(),
            FullTokensPerSecond: seqLen / fullSeconds[0],
            MedianFullTokensPerSecond: seqLen / median,
            tokens);
    }

    /// <summary>
    /// Remplit tout le contexte : part de BOS et réinjecte à chaque position le token
    /// le plus probable (argmax). Contrairement à la vraie génération, on ne s'arrête
    /// pas si le modèle produit BOS : il faut le même nombre de positions à chaque fois.
    /// </summary>
    /// <param name="transformer">Le modèle à mesurer.</param>
    /// <param name="shortTimestamp">Instant où le contexte court a été atteint.</param>
    /// <returns>Les tokens choisis, un par position.</returns>
    private static int[] RunOnce(Transformer transformer, out long shortTimestamp)
    {
        int seqLen = transformer.Config.SeqLen;
        int shortLength = Math.Min(ShortContext, seqLen);
        var tokens = new int[seqLen];
        shortTimestamp = 0;

        int token = TokenGenerator.BosToken;
        for (int position = 0; position < seqLen; position++)
        {
            float[] logits = transformer.Forward(token, position);
            token = Sampler.ArgMax(logits);
            tokens[position] = token;

            if (position == shortLength - 1)
            {
                shortTimestamp = Stopwatch.GetTimestamp();
            }
        }

        return tokens;
    }
}
