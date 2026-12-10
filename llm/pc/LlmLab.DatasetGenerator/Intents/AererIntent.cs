namespace LlmLab.DatasetGenerator.Intents;

/// <summary>
/// « Faut-il aérer ? » : la première intention qui a besoin de DEUX sources, la météo dehors et
/// les mesures de la pièce. Champs : <c>meteo</c>, <c>temp_ext</c>, <c>temp</c>, <c>hum</c>, <c>cov</c>.
/// </summary>
/// <remarks>
/// Ajoutée au module 4 pour que le modèle apprenne à enchaîner deux appels d'outils et à combiner
/// leurs résultats. Elle n'est PAS dans <see cref="IntentCatalog.All"/> : le corpus du module 2
/// (verrouillé par un test) ne doit pas changer.
/// <para>
/// La règle n'utilise que des seuils (« 27 degrés ou plus », « 22 degrés ou moins »), jamais la
/// comparaison de deux nombres entre eux (« plus frais dehors que dedans ») : c'est beaucoup plus
/// facile à apprendre pour un modèle de cette taille.
/// </para>
/// </remarks>
public sealed class AererIntent : IIntent
{
    /// <summary>Jusqu'à cette température extérieure (degrés), ouvrir rafraîchit une pièce chaude.</summary>
    internal const int FreshOutsideUpTo = 22;

    /// <inheritdoc />
    public string Name => "aerer";

    /// <inheritdoc />
    public IReadOnlyList<string> Situations { get; } =
        ["charge", "charge_mauvais_temps", "mauvais_temps", "rafraichir", "inutile"];

    /// <inheritdoc />
    public Scenario Draw(Random random)
    {
        (string meteo, int tempExt) = Weather.DrawNow(random);
        Field[] fields =
        [
            new("meteo", meteo), new("temp_ext", tempExt),
            new("temp", Air.DrawTemp(random)), new("hum", Air.DrawHum(random)),
            new("cov", Dice.Pick(random, Air.CovLevels)),
        ];
        return new Scenario(Classify(fields), fields);
    }

    /// <inheritdoc />
    public string Classify(IReadOnlyList<Field> fields) =>
        Classify(fields.Text("meteo"), fields.Int("temp_ext"), fields.Int("temp"), fields.Text("cov"));

    /// <summary>
    /// La règle, par ordre de priorité : l'air chargé d'abord (il faut aérer, même brièvement),
    /// puis le mauvais temps (on garde fermé), puis la chaleur (on ouvre si dehors c'est frais).
    /// </summary>
    public static string Classify(string meteo, int tempExt, int temp, string cov)
    {
        bool badWeather = meteo is "pluie" or "neige" or "orage";

        if (cov == "haut")
        {
            return badWeather ? "charge_mauvais_temps" : "charge";
        }

        if (badWeather)
        {
            return "mauvais_temps";
        }

        return temp >= Air.HotFrom && tempExt <= FreshOutsideUpTo ? "rafraichir" : "inutile";
    }
}
