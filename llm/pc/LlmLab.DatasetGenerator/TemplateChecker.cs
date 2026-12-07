using LlmLab.DatasetGenerator.Intents;

namespace LlmLab.DatasetGenerator;

/// <summary>
/// Vérifie que les fichiers de phrases et les classes d'intentions sont d'accord entre eux.
/// </summary>
/// <remarks>
/// Les phrases sont du texte libre, donc faciles à casser : une section mal nommée, un marqueur
/// mal orthographié, un chiffre oublié. Ce contrôle joue le rôle du compilateur pour elles.
/// </remarks>
public static class TemplateChecker
{
    /// <summary>Nombre minimal de gabarits par situation : en dessous, le modèle répéterait toujours la même phrase.</summary>
    public const int MinimumTemplatesPerSituation = 5;

    /// <summary>Renvoie la liste des problèmes trouvés (vide si tout est correct).</summary>
    public static List<string> Check(IReadOnlyList<IIntent> intents, PhraseBook phrases)
    {
        var problems = new List<string>();
        foreach (IIntent intent in intents)
        {
            IReadOnlyList<string> sections = phrases.SituationsOf(intent.Name);

            // Section du fichier que le code ne demande jamais : sans doute une faute de frappe.
            foreach (string section in sections.Except(intent.Situations))
            {
                problems.Add($"{intent.Name}.txt : la section [{section}] ne correspond à aucune situation.");
            }

            foreach (string situation in intent.Situations)
            {
                if (!sections.Contains(situation))
                {
                    problems.Add($"{intent.Name}.txt : section [{situation}] manquante.");
                    continue;
                }

                IReadOnlyList<string> templates = phrases.TemplatesOf(intent.Name, situation);
                if (templates.Count < MinimumTemplatesPerSituation)
                {
                    problems.Add($"{intent.Name}.txt, [{situation}] : {templates.Count} phrase(s), "
                        + $"il en faut au moins {MinimumTemplatesPerSituation}.");
                }

                // Les marqueurs permis dépendent des champs de la situation : on en tire une pour les connaître.
                IReadOnlyCollection<string>? allowed = FindAllowedMarkers(intent, situation);
                if (allowed is null)
                {
                    problems.Add($"{intent.Name} : la situation [{situation}] n'est jamais tirée par Draw().");
                    continue;
                }

                foreach (string template in templates)
                {
                    string? problem = Markers.FindProblem(template, allowed);
                    if (problem is not null)
                    {
                        problems.Add($"{intent.Name}.txt, [{situation}] : « {template} » {problem}.");
                    }
                }
            }
        }

        return problems;
    }

    /// <summary>Nombre total de gabarits écrits dans les fichiers, pour les intentions données.</summary>
    public static int CountTemplates(IReadOnlyList<IIntent> intents, PhraseBook phrases) =>
        intents.Sum(intent => intent.Situations.Sum(situation => phrases.TemplatesOf(intent.Name, situation).Count));

    /// <summary>Nombre total de phrases différentes une fois les variantes <c>{a|b}</c> développées.</summary>
    public static long CountVariants(IReadOnlyList<IIntent> intents, PhraseBook phrases) =>
        intents.Sum(intent => intent.Situations.Sum(situation =>
            phrases.TemplatesOf(intent.Name, situation).Sum(Spintax.CountVariants)));

    /// <summary>
    /// Tire des situations jusqu'à tomber sur celle demandée, et renvoie ses marqueurs permis ;
    /// <c>null</c> si elle n'apparaît jamais.
    /// </summary>
    private static IReadOnlyCollection<string>? FindAllowedMarkers(IIntent intent, string situation)
    {
        // Graine fixe : le contrôle donne le même résultat à chaque lancement.
        var random = new Random(12345);
        for (int attempt = 0; attempt < 100_000; attempt++)
        {
            Scenario scenario = intent.Draw(random);
            if (scenario.Situation == situation)
            {
                return DatasetBuilder.AllowedMarkers(scenario);
            }
        }

        return null;
    }
}
