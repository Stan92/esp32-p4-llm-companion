namespace LlmLab.DatasetGenerator;

/// <summary>Les trois parts d'un jeu de données.</summary>
public enum DatasetSplit
{
    /// <summary>Entraînement : ce que le modèle voit et sur quoi ses poids sont corrigés.</summary>
    Train,

    /// <summary>Validation : jamais vu à l'entraînement, sert à mesurer la « val loss » pendant l'entraînement.</summary>
    Validation,

    /// <summary>Test : jamais vu non plus, réservé au banc d'évaluation final (étape 5).</summary>
    Test,
}

/// <summary>
/// Décide dans quelle part va chaque ENTRÉE (et donc tous les exemples qui la partagent).
/// </summary>
/// <remarks>
/// Deux règles :
/// <list type="number">
/// <item>Une même entrée ne va que dans une seule part. Le jeu de test ne contient donc que des
/// entrées que le modèle n'a jamais vues : c'est ce qui évite le « jeu de test contaminé ».</item>
/// <item>La répartition se fait situation par situation. Chaque situation garde la majorité de
/// ses entrées à l'entraînement ; une situation qui a très peu d'entrées possibles (par exemple
/// « aucune note », qui n'en a qu'une) reste entièrement à l'entraînement, sinon le modèle ne
/// la verrait jamais.</item>
/// </list>
/// </remarks>
public static class SplitPlanner
{
    /// <summary>Part des entrées d'une situation envoyée en validation, et autant en test (en pourcentage).</summary>
    public const int HeldOutPercent = 5;

    /// <summary>En dessous de ce nombre d'entrées différentes, une situation reste entièrement à l'entraînement.</summary>
    public const int MinimumInputsToHoldOut = 10;

    /// <summary>Construit la répartition : pour chaque entrée, sa part.</summary>
    /// <exception cref="InvalidOperationException">Une même entrée est associée à deux situations différentes.</exception>
    public static IReadOnlyDictionary<string, DatasetSplit> Plan(IEnumerable<Example> examples)
    {
        // 1. Regrouper les entrées différentes par (intention, situation).
        var situationOfInput = new Dictionary<string, (string Intent, string Situation)>();
        foreach (Example example in examples)
        {
            var group = (example.Intent, example.Situation);
            if (situationOfInput.TryGetValue(example.Input, out var known))
            {
                // La même entrée doit toujours mener à la même situation. Sinon le jeu de données
                // se contredirait : mêmes mesures, mais tantôt « tout va bien », tantôt « aère ».
                if (known != group)
                {
                    throw new InvalidOperationException(
                        $"L'entrée {example.Input} mène à deux situations : [{known.Situation}] et [{example.Situation}].");
                }
            }
            else
            {
                situationOfInput.Add(example.Input, group);
            }
        }

        // 2. Dans chaque groupe, mettre de côté quelques entrées.
        var plan = new Dictionary<string, DatasetSplit>();
        foreach (var group in situationOfInput.GroupBy(pair => pair.Value, pair => pair.Key))
        {
            // Tri par hachage : un ordre « mélangé » mais toujours le même. Trier par ordre
            // alphabétique mettrait de côté des valeurs voisines (toutes les températures basses…).
            // Le second critère départage deux entrées de même hachage.
            List<string> inputs = [.. group
                .OrderBy(StableHash.Fnv1a)
                .ThenBy(input => input, StringComparer.Ordinal)];

            int heldOut = inputs.Count < MinimumInputsToHoldOut
                ? 0
                : Math.Max(1, inputs.Count * HeldOutPercent / 100);

            for (int i = 0; i < inputs.Count; i++)
            {
                plan[inputs[i]] = i < heldOut ? DatasetSplit.Test
                    : i < 2 * heldOut ? DatasetSplit.Validation
                    : DatasetSplit.Train;
            }
        }

        return plan;
    }
}
