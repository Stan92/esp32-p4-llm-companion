namespace LlmLab.Evaluation;

/// <summary>Une ligne du rapport : une entrée, la réponse obtenue et son jugement.</summary>
public sealed record EvaluationResult(string Input, GeneratedResponse Response, Judgment Judgment);

/// <summary>Le rapport complet d'une évaluation.</summary>
/// <param name="Results">Un résultat par entrée (et par répétition).</param>
public sealed record EvaluationReport(IReadOnlyList<EvaluationResult> Results)
{
    /// <summary>Nombre total de réponses jugées.</summary>
    public int Total => Results.Count;

    /// <summary>Nombre de réponses ayant reçu ce verdict.</summary>
    public int Count(Verdict verdict) => Results.Count(result => result.Judgment.Verdict == verdict);

    /// <summary>Part de réponses valides, entre 0 et 1 (0 si le rapport est vide).</summary>
    public double ValidShare => Total == 0 ? 0 : Count(Verdict.Valid) / (double)Total;

    /// <summary>Nombre total de tokens écrits par le modèle.</summary>
    public int GeneratedTokens => Results.Sum(result => result.Response.GeneratedTokens);

    /// <summary>Les résultats regroupés par intention, dans l'ordre alphabétique.</summary>
    public IEnumerable<IGrouping<string, EvaluationResult>> ByIntent() =>
        Results.GroupBy(result => result.Judgment.Intent).OrderBy(group => group.Key, StringComparer.Ordinal);

    /// <summary>Les résultats regroupés par (intention, situation attendue).</summary>
    public IEnumerable<IGrouping<(string Intent, string Situation), EvaluationResult>> BySituation() =>
        Results.GroupBy(result => (result.Judgment.Intent, result.Judgment.ExpectedSituation))
               .OrderBy(group => group.Key.Intent, StringComparer.Ordinal)
               .ThenBy(group => group.Key.ExpectedSituation, StringComparer.Ordinal);
}

/// <summary>Fait répondre un générateur à une liste d'entrées et juge chaque réponse.</summary>
public static class Evaluator
{
    /// <summary>Lance l'évaluation.</summary>
    /// <param name="inputs">Entrées à soumettre.</param>
    /// <param name="generator">Ce qui répond (le modèle).</param>
    /// <param name="judge">Ce qui juge.</param>
    /// <param name="repetitions">Nombre de réponses demandées par entrée. Utile seulement avec une
    /// température supérieure à 0 : à température 0, la réponse est toujours la même.</param>
    /// <param name="progress">Appelé après chaque entrée avec le nombre d'entrées traitées (facultatif).</param>
    public static EvaluationReport Run(
        IReadOnlyList<string> inputs,
        IResponseGenerator generator,
        ResponseJudge judge,
        int repetitions = 1,
        Action<int>? progress = null)
    {
        ArgumentOutOfRangeException.ThrowIfNegativeOrZero(repetitions);

        var results = new List<EvaluationResult>(inputs.Count * repetitions);
        for (int i = 0; i < inputs.Count; i++)
        {
            for (int repetition = 0; repetition < repetitions; repetition++)
            {
                GeneratedResponse response = generator.Generate(inputs[i]);
                Judgment judgment = judge.Judge(inputs[i], response.Text, response.Finished);
                results.Add(new EvaluationResult(inputs[i], response, judgment));
            }

            // « ?. » : n'appelle Invoke que si progress n'est pas null.
            progress?.Invoke(i + 1);
        }

        return new EvaluationReport(results);
    }

    /// <summary>
    /// Lit les entrées différentes d'un fichier du jeu de données (une ligne = entrée + phrase).
    /// La phrase de référence est ignorée : le juge recalcule lui-même ce qui est attendu.
    /// </summary>
    /// <exception cref="FormatException">Une ligne ne commence pas par une entrée entre chevrons.</exception>
    public static IReadOnlyList<string> ReadDistinctInputs(IEnumerable<string> lines)
    {
        var seen = new HashSet<string>();
        var inputs = new List<string>();
        foreach (string line in lines)
        {
            if (line.Length == 0)
            {
                continue;
            }

            int end = line.IndexOf('>');
            if (!line.StartsWith('<') || end < 0)
            {
                throw new FormatException($"Ligne sans entrée : « {line} ».");
            }

            string input = line[..(end + 1)];
            // HashSet.Add renvoie false si l'élément y était déjà : on garde l'ordre du fichier.
            if (seen.Add(input))
            {
                inputs.Add(input);
            }
        }

        return inputs;
    }
}
