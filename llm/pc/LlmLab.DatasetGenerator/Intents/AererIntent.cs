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

    /// <summary>
    /// Un tirage sur <c>HotOutsideOneIn</c> est forcé dans la zone « pièce chaude, et trop chaud
    /// dehors pour rafraîchir en ouvrant ».
    /// </summary>
    /// <remarks>
    /// Au hasard seul, cette zone est rare : la température extérieure est tirée entre -20 et
    /// 45 degrés, donc une pièce chaude tombe trois fois sur quatre sur un extérieur frais. Mesuré
    /// sur un modèle entraîné ainsi (la zone n'avait alors pas de phrases à elle) : il retenait « pièce chaude par temps sec, donc ouvre » et
    /// conseillait d'ouvrir à tort une fois sur cinq quand il faisait plus de 22 degrés dehors.
    /// Avec ce tirage forcé, la zone pèse à peu près autant que celle où il faut ouvrir.
    /// </remarks>
    internal const int HotOutsideOneIn = 10;

    /// <summary>
    /// Un tirage sur <c>ColdOutsideOneIn</c> est forcé dans la zone « pièce chaude, et moins de
    /// dix degrés dehors » : il faut ouvrir.
    /// </summary>
    /// <remarks>
    /// Contrepoids du tirage précédent. Une fois les « 30 » et les « 40 » devenus fréquents dehors,
    /// un modèle entraîné sans ce contrepoids prenait « 3 degrés » et « 4 degrés » pour de la
    /// chaleur une fois sur cinq, et répondait qu'il ne faisait pas frais dehors. Les températures
    /// à un seul chiffre doivent donc être vues souvent, elles aussi, à côté d'une pièce chaude.
    /// </remarks>
    internal const int ColdOutsideOneIn = 30;

    /// <summary>
    /// Un tirage sur <c>ThresholdOneIn</c> est forcé tout près du seuil extérieur : pièce
    /// chaude, et de <see cref="ThresholdFrom"/> à <see cref="ThresholdTo"/> degrés dehors.
    /// </summary>
    /// <remarks>
    /// Le seuil est à <see cref="FreshOutsideUpTo"/> degrés : jusque-là on ouvre, au-delà on
    /// garde fermé. Les deux tirages précédents couvrent large (de 23 à 45 degrés, de 0 à 9),
    /// si bien que les quelques degrés autour du seuil étaient peu vus. Mesuré sur un modèle
    /// entraîné sans ce tirage : aucune erreur loin du seuil, mais une réponse fausse sur quatre
    /// entre 18 et 22 degrés dehors, où il gardait fermé à tort (il plaçait son seuil vers 20).
    /// La plage du tirage penche du côté frais : au-dessus du seuil, le tirage « trop chaud
    /// dehors » apporte déjà sa part, et les deux côtés pèsent ainsi à peu près autant.
    /// </remarks>
    internal const int ThresholdOneIn = 12;

    /// <summary>Première température extérieure du tirage forcé autour du seuil.</summary>
    internal const int ThresholdFrom = FreshOutsideUpTo - 5;

    /// <summary>Dernière température extérieure du tirage forcé autour du seuil.</summary>
    internal const int ThresholdTo = FreshOutsideUpTo + 3;

    /// <summary>Les temps secs du tirage « moins de dix degrés dehors ».</summary>
    private static readonly (string Meteo, int MaxTempExt)[] ColdDryWeather =
        [("soleil", 9), ("nuages", 9), ("brouillard", 9), (Weather.ClearNight, 9)];

    /// <summary>Les temps secs qui peuvent dépasser <see cref="FreshOutsideUpTo"/> degrés, avec leur maximum.</summary>
    private static readonly (string Meteo, int MaxTempExt)[] HotDryWeather =
        [("soleil", Weather.MaxTempExt), ("nuages", Weather.MaxTempExt), (Weather.ClearNight, Weather.MaxClearNightTempExt)];

    /// <inheritdoc />
    public string Name => "aerer";

    /// <inheritdoc />
    public IReadOnlyList<string> Situations { get; } =
        ["charge", "charge_mauvais_temps", "mauvais_temps", "rafraichir", "chaud_dehors", "inutile"];

    /// <inheritdoc />
    public Scenario Draw(Random random)
    {
        Field[] fields =
            random.Next(HotOutsideOneIn) == 0 ? DrawHotRoom(random, HotDryWeather, FreshOutsideUpTo + 1)
            : random.Next(ColdOutsideOneIn) == 0 ? DrawHotRoom(random, ColdDryWeather, 0)
            : random.Next(ThresholdOneIn) == 0 ? DrawHotRoom(random, ThresholdDryWeather, ThresholdFrom)
            : DrawAnywhere(random);
        return new Scenario(Classify(fields), fields);
    }

    /// <summary>Les temps secs du tirage forcé autour du seuil extérieur.</summary>
    private static readonly (string Meteo, int MaxTempExt)[] ThresholdDryWeather =
        [("soleil", ThresholdTo), ("nuages", ThresholdTo), (Weather.ClearNight, ThresholdTo)];

    /// <summary>Le tirage ordinaire : chaque valeur au hasard dans toute sa plage.</summary>
    private static Field[] DrawAnywhere(Random random)
    {
        (string meteo, int tempExt) = Weather.DrawNow(random);
        return
        [
            new("meteo", meteo), new("temp_ext", tempExt),
            new("temp", Air.DrawTemp(random)), new("hum", Air.DrawHum(random)),
            new("cov", Dice.Pick(random, Air.CovLevels)),
        ];
    }

    /// <summary>
    /// Les tirages forcés : temps sec, air correct, pièce chaude. Dehors, la température est
    /// tirée entre <paramref name="minTempExt"/> et le maximum du temps choisi : plus de
    /// <see cref="FreshOutsideUpTo"/> degrés (situation « chaud_dehors »), de zéro à neuf
    /// degrés (situation « rafraichir »), ou quelques degrés de part et d'autre du seuil.
    /// </summary>
    private static Field[] DrawHotRoom(Random random, (string Meteo, int MaxTempExt)[] weather, int minTempExt)
    {
        (string meteo, int maxTempExt) = Dice.Pick(random, weather);
        return
        [
            new("meteo", meteo), new("temp_ext", Dice.Between(random, minTempExt, maxTempExt)),
            new("temp", Dice.Between(random, Air.HotFrom, Air.MaxTemp)), new("hum", Air.DrawHum(random)),
            new("cov", Dice.Pick(random, CorrectAir)),
        ];
    }

    /// <summary>Les niveaux de <c>cov</c> pour lesquels l'air n'est pas chargé.</summary>
    private static readonly string[] CorrectAir = ["bas", "moyen"];

    /// <inheritdoc />
    public string Classify(IReadOnlyList<Field> fields) =>
        Classify(fields.Text("meteo"), fields.Int("temp_ext"), fields.Int("temp"), fields.Text("cov"));

    /// <summary>
    /// La règle, par ordre de priorité : l'air chargé d'abord (il faut aérer, même brièvement),
    /// puis le mauvais temps (on garde fermé), puis la chaleur (on ouvre si dehors c'est frais,
    /// on garde fermé sinon).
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

        if (temp < Air.HotFrom)
        {
            return "inutile";
        }

        return tempExt <= FreshOutsideUpTo ? "rafraichir" : "chaud_dehors";
    }
}
