namespace LlmLab.DatasetGenerator.Intents;

/// <summary>La météo extérieure, partagée par les intentions <c>meteo</c>, <c>sortie</c>, <c>aerer</c> et <c>prevision</c>.</summary>
internal static class Weather
{
    /// <summary>
    /// Le ciel dégagé quand il fait nuit. Un mot à part : sans lui, le modèle annoncerait
    /// « grand soleil » à 23 heures. Les autres temps (pluie, neige...) se disent de la même
    /// façon le jour et la nuit, et gardent leur mot.
    /// </summary>
    public const string ClearNight = "nuit";

    /// <summary>Les six types de temps d'une journée : valeurs du champ <c>demain</c> (la prévision).</summary>
    public static readonly IReadOnlyList<string> Kinds = ["soleil", "nuages", "pluie", "neige", "orage", "brouillard"];

    /// <summary>
    /// Valeurs possibles du champ <c>meteo</c> (le temps qu'il fait maintenant) : les six mots
    /// de <see cref="Kinds"/> et <see cref="ClearNight"/>. Le firmware traduit sa source météo vers ces sept mots.
    /// </summary>
    public static readonly IReadOnlyList<string> NowKinds = [.. Kinds, ClearNight];

    /// <summary>Plus petite température extérieure vue par le modèle (degrés).</summary>
    public const int MinTempExt = -20;

    /// <summary>Plus grande température extérieure vue par le modèle (degrés).</summary>
    public const int MaxTempExt = 45;

    /// <summary>Plus grande température d'une nuit claire : pas de canicule à 45 degrés en pleine nuit.</summary>
    public const int MaxClearNightTempExt = 32;

    /// <summary>Tire le temps d'une journée (un des six mots de <see cref="Kinds"/>) et une température cohérente.</summary>
    public static (string Meteo, int TempExt) Draw(Random random) => Draw(random, Kinds);

    /// <summary>Tire le temps qu'il fait maintenant (un des sept mots de <see cref="NowKinds"/>) et une température cohérente.</summary>
    public static (string Meteo, int TempExt) DrawNow(Random random) => Draw(random, NowKinds);

    private static (string Meteo, int TempExt) Draw(Random random, IReadOnlyList<string> kinds)
    {
        string meteo = Dice.Pick(random, kinds);

        // Bornes par type de temps : sans elles, on fabriquerait de la neige à 35 degrés,
        // et le modèle apprendrait des phrases absurdes.
        // La plage globale (-20 à 45 degrés) est volontairement large : la température extérieure
        // vient d'un service météo, c'est la seule valeur que le firmware ne maîtrise pas.
        int tempExt = meteo switch
        {
            "neige" => Dice.Between(random, MinTempExt, 3),
            "pluie" => Dice.Between(random, -2, 35),
            "orage" => Dice.Between(random, 10, MaxTempExt),
            "brouillard" => Dice.Between(random, -10, 18),
            ClearNight => Dice.Between(random, MinTempExt, MaxClearNightTempExt),
            _ => Dice.Between(random, MinTempExt, MaxTempExt),
        };

        return (meteo, tempExt);
    }
}
