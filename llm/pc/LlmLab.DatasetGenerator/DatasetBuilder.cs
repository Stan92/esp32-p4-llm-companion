using LlmLab.DatasetGenerator.Intents;

namespace LlmLab.DatasetGenerator;

/// <summary>
/// Fabrique les exemples : choisit une intention, tire une situation, choisit une phrase,
/// applique ses variantes et vérifie le résultat.
/// </summary>
/// <remarks>
/// Constructeur principal (C# 12) : les paramètres écrits après le nom de la classe sont
/// utilisables dans toute la classe, sans déclarer de champs à la main.
/// </remarks>
/// <param name="intents">Intentions à couvrir ; chacune a la même chance d'être tirée.</param>
/// <param name="phrases">Gabarits de phrases.</param>
public sealed class DatasetBuilder(IReadOnlyList<IIntent> intents, PhraseBook phrases)
{
    /// <summary>Fabrique un exemple.</summary>
    /// <exception cref="InvalidOperationException">La phrase obtenue enfreint une règle (chiffre, marqueur inconnu).</exception>
    public Example Next(Random random)
    {
        IIntent intent = intents[random.Next(intents.Count)];
        Scenario scenario = intent.Draw(random);

        string template = phrases.Pick(intent.Name, scenario.Situation, random);
        string output = Spintax.Expand(template, random);

        // Garde-fou : une phrase fautive arrête tout, plutôt que de polluer 100 000 lignes en silence.
        string? problem = Markers.FindProblem(output, AllowedMarkers(scenario));
        if (problem is not null)
        {
            throw new InvalidOperationException(
                $"Intention « {intent.Name} », situation [{scenario.Situation}] : la phrase « {output} » {problem}.");
        }

        string input = ExampleFormat.FormatInput(intent.Name, scenario.Fields);
        return new Example(intent.Name, scenario.Situation, input, output);
    }

    /// <summary>
    /// Fabrique <paramref name="count"/> exemples. Même graine = mêmes exemples, dans le même ordre :
    /// le jeu de données peut être refabriqué à l'identique, il n'a donc pas besoin d'être dans Git.
    /// </summary>
    /// <remarks>Itérateur (<c>yield return</c>) : les exemples sont produits un par un, sans tout garder en mémoire.</remarks>
    public IEnumerable<Example> Generate(int count, int seed)
    {
        var random = new Random(seed);
        for (int i = 0; i < count; i++)
        {
            yield return Next(random);
        }
    }

    /// <summary>Les marqueurs qu'une phrase a le droit d'utiliser : ceux des champs numériques de la situation.</summary>
    /// <remarks>
    /// Un champ texte comme <c>meteo=pluie</c> n'a pas de marqueur : la phrase dit « il pleut »
    /// avec ses propres mots. Seules les valeurs chiffrées passent par un marqueur.
    /// </remarks>
    public static IReadOnlyCollection<string> AllowedMarkers(Scenario scenario) =>
        [.. scenario.Fields.Where(field => int.TryParse(field.Value, out _)).Select(field => field.Marker)];
}
