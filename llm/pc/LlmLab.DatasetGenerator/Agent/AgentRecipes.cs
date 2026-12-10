using LlmLab.DatasetGenerator.Intents;

namespace LlmLab.DatasetGenerator.Agent;

/// <summary>
/// La « recette » d'une intention en mode agent : de quels outils elle a besoin, et dans quel ordre.
/// </summary>
/// <remarks>
/// Au module 2, toutes les valeurs étaient dans la demande : <c>&lt;intent=sortie;meteo=pluie;temp_ext=9&gt;</c>.
/// Au module 4, la demande est plus pauvre (<c>&lt;intent=sortie&gt;</c>) et le modèle va chercher ce qui
/// manque. La recette dit où va chaque champ : dans la demande, ou dans le résultat d'un outil.
/// </remarks>
/// <param name="Intent">L'intention (ses tirages et sa règle <c>Classify</c> ne changent pas).</param>
/// <param name="Tools">Outils nécessaires, dans l'ordre où le modèle doit les appeler.</param>
/// <param name="ExtraFields">
/// Champs qu'un outil rend mais dont l'intention ne se sert pas, à tirer en plus. Exemple :
/// <c>confort</c> ne regarde que la température et l'humidité, mais le capteur rend aussi <c>cov</c>.
/// <c>null</c> s'il n'y en a pas.
/// </param>
public sealed record AgentRecipe(
    IIntent Intent,
    IReadOnlyList<ToolSpec> Tools,
    Func<Random, IReadOnlyList<Field>>? ExtraFields = null);

/// <summary>Les recettes de toutes les intentions du mode agent.</summary>
public static class AgentRecipes
{
    /// <summary>
    /// Une recette par intention : les sept de <see cref="IntentCatalog.All"/>, <c>aerer</c> qui
    /// enchaîne deux outils, les deux intentions des prévisions (<c>prevision</c>, <c>parapluie</c>)
    /// le baromètre (<c>barometre</c>) et le rappel de la fenêtre ouverte (<c>fenetre</c>).
    /// </summary>
    public static IReadOnlyList<AgentRecipe> All { get; } =
    [
        // Actions : l'outil est toujours appelé. L'argument (la durée) vient de la demande.
        new(new PomodoroStartIntent(), [ToolCatalog.StartPomodoro]),
        new(new PomodoroStopIntent(), [ToolCatalog.StopPomodoro]),

        // Lectures : l'outil n'est appelé que si la demande ne contient pas déjà l'information.
        new(new MeteoIntent(), [ToolCatalog.GetWeather]),
        new(new SortieIntent(), [ToolCatalog.GetWeather]),
        new(new AirEtatIntent(), [ToolCatalog.ReadEnvironment]),
        new(new AirConseilIntent(), [ToolCatalog.ReadEnvironment]),
        new(new ConfortIntent(), [ToolCatalog.ReadEnvironment],
            ExtraFields: random => [new Field("cov", Dice.Pick(random, Air.CovLevels))]),

        // Deux outils à la suite : la météo dehors, puis les mesures de la pièce.
        new(new AererIntent(), [ToolCatalog.GetWeather, ToolCatalog.ReadEnvironment]),

        // Les prévisions (tuile « Prévisions » de la carte) : demain, puis le risque de pluie.
        new(new PrevisionIntent(), [ToolCatalog.GetForecast]),
        new(new ParapluieIntent(), [ToolCatalog.GetRain]),

        // Le baromètre de la carte : la tendance de la pression, sans réseau.
        new(new BarometreIntent(), [ToolCatalog.GetPressure]),

        // Le rappel « fenêtre ouverte » : la carte dépose la demande avec toutes ses valeurs,
        // il n'y a donc rien à aller chercher. Aucun outil.
        new(new FenetreIntent(), []),
    ];

    /// <summary>Les intentions du mode agent (pour vérifier les gabarits et juger les réponses).</summary>
    public static IReadOnlyList<IIntent> Intents { get; } = [.. All.Select(recipe => recipe.Intent)];

    /// <summary>Cherche la recette d'une intention ; <c>null</c> si elle n'existe pas.</summary>
    public static AgentRecipe? Find(string intentName) => All.FirstOrDefault(recipe => recipe.Intent.Name == intentName);
}
