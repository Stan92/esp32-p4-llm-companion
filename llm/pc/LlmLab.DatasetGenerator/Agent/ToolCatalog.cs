namespace LlmLab.DatasetGenerator.Agent;

/// <summary>La description d'un outil : son nom, ce qu'il reçoit, ce qu'il rend.</summary>
/// <remarks>
/// C'est l'équivalent, en miniature, de la « définition d'outil » qu'on donne à un grand modèle
/// (un nom, un schéma de paramètres). Ici le modèle ne lit pas cette description : il apprend
/// les outils par l'exemple, dans les données d'entraînement.
/// </remarks>
/// <param name="Name">Nom écrit par le modèle, ex. <c>get_weather</c>.</param>
/// <param name="ArgumentField">Champ de la demande recopié entre les parenthèses (ex. <c>min</c>), ou <c>null</c> s'il n'y a pas d'argument.</param>
/// <param name="ResultFields">Champs que l'outil peut rendre, dans l'ordre où ils sont écrits.</param>
/// <param name="IsAction">
/// <c>true</c> : l'outil FAIT quelque chose (lancer un Pomodoro) ; il est toujours appelé.
/// <c>false</c> : l'outil ne fait que LIRE une information ; inutile de l'appeler si la demande la contient déjà.
/// </param>
public sealed record ToolSpec(string Name, string? ArgumentField, IReadOnlyList<string> ResultFields, bool IsAction);

/// <summary>La liste fermée des outils du compagnon.</summary>
/// <remarks>
/// « Fermée » : le modèle ne peut appeler que ceux-ci, et le décodage contraint (étape 4) le garantit.
/// Sur la carte (module 5), chacun a une vraie implémentation : capteur BME680, Pomodoro, météo, prévisions.
/// </remarks>
public static class ToolCatalog
{
    /// <summary>Météo extérieure. Rend le type de temps et la température.</summary>
    public static readonly ToolSpec GetWeather = new("get_weather", null, ["meteo", "temp_ext"], IsAction: false);

    /// <summary>Capteur de la pièce (BME680). Rend température, humidité et niveau de COV.</summary>
    public static readonly ToolSpec ReadEnvironment = new("read_environment", null, ["temp", "hum", "cov"], IsAction: false);

    /// <summary>Lance un Pomodoro de <c>min</c> minutes. Rend le nombre de Pomodoros déjà faits aujourd'hui.</summary>
    public static readonly ToolSpec StartPomodoro = new("start_pomodoro", "min", ["pomodoros"], IsAction: true);

    /// <summary>Arrête le Pomodoro en cours. Rend le compteur du jour et, s'il est allé au bout, la pause proposée.</summary>
    public static readonly ToolSpec StopPomodoro = new("stop_pomodoro", null, ["pomodoros", "pause"], IsAction: true);

    /// <summary>Prévision pour demain. Rend le type de temps et les températures extrêmes de la journée.</summary>
    public static readonly ToolSpec GetForecast = new("get_forecast", null, ["demain", "temp_min", "temp_max"], IsAction: false);

    /// <summary>Risque de pluie des prochaines heures : la plus forte probabilité, de 0 à 100.</summary>
    public static readonly ToolSpec GetRain = new("get_rain", null, ["risque"], IsAction: false);

    /// <summary>Baromètre de la carte : la tendance de la pression sur les trois dernières heures.</summary>
    public static readonly ToolSpec GetPressure = new("get_pressure", null, ["tendance"], IsAction: false);

    /// <summary>Tous les outils que le modèle connaît.</summary>
    public static IReadOnlyList<ToolSpec> All { get; } =
        [GetWeather, ReadEnvironment, StartPomodoro, StopPomodoro, GetForecast, GetRain, GetPressure];

    /// <summary>Cherche un outil par son nom ; <c>null</c> s'il n'existe pas.</summary>
    public static ToolSpec? Find(string name) => All.FirstOrDefault(tool => tool.Name == name);
}
