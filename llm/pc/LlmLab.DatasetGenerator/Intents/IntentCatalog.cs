namespace LlmLab.DatasetGenerator.Intents;

/// <summary>La liste des intentions couvertes par le jeu de données.</summary>
public static class IntentCatalog
{
    /// <summary>Les 7 intentions de l'assistant de bureau et de la qualité de l'air.</summary>
    /// <remarks>Pour en ajouter une : une classe <see cref="IIntent"/>, une ligne ici, un fichier dans <c>Templates</c>.</remarks>
    public static IReadOnlyList<IIntent> All { get; } =
    [
        new PomodoroStartIntent(),
        new PomodoroStopIntent(),
        new MeteoIntent(),
        new SortieIntent(),
        new AirEtatIntent(),
        new AirConseilIntent(),
        new ConfortIntent(),
    ];
}
