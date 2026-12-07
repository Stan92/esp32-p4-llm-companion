namespace LlmLab.DatasetGenerator.Intents;

/// <summary>
/// Les mesures du capteur BME680, partagées par <c>air_etat</c>, <c>air_conseil</c> et <c>confort</c>,
/// avec les seuils qui décident de ce qu'on en dit.
/// </summary>
/// <remarks>
/// Ces seuils sont des choix de ce projet (confort de bureau), pas des normes. Ils sont
/// regroupés ici pour être modifiés à un seul endroit.
/// </remarks>
internal static class Air
{
    /// <summary>Niveaux du champ <c>cov</c> (composés organiques volatils : l'air « chargé »).
    /// Le firmware convertira la mesure brute du capteur en un de ces trois mots.</summary>
    public static readonly IReadOnlyList<string> CovLevels = ["bas", "moyen", "haut"];

    /// <summary>À partir de cette température intérieure (degrés), on dit qu'il fait chaud.</summary>
    public const int HotFrom = 27;

    /// <summary>Jusqu'à cette température intérieure (degrés), on dit qu'il fait froid.</summary>
    public const int ColdUpTo = 17;

    /// <summary>En dessous de cette humidité (%), l'air est sec.</summary>
    public const int DryBelow = 30;

    /// <summary>Au-dessus de cette humidité (%), l'air est humide.</summary>
    public const int HumidAbove = 70;

    /// <summary>Tire une température intérieure (5 à 40 degrés).</summary>
    /// <remarks>
    /// Plage volontairement plus large qu'un bureau normal : le modèle doit avoir vu toutes les
    /// valeurs que le capteur peut lui envoyer (pièce non chauffée l'hiver, canicule l'été).
    /// Hors de cette plage, le firmware devra borner la valeur envoyée au modèle.
    /// </remarks>
    public static int DrawTemp(Random random) => Dice.Between(random, MinTemp, MaxTemp);

    /// <summary>Tire une humidité (10 à 95 %).</summary>
    public static int DrawHum(Random random) => Dice.Between(random, MinHum, MaxHum);

    /// <summary>Plus petite température intérieure vue par le modèle (degrés).</summary>
    public const int MinTemp = 5;

    /// <summary>Plus grande température intérieure vue par le modèle (degrés).</summary>
    public const int MaxTemp = 40;

    /// <summary>Plus petite humidité vue par le modèle (%).</summary>
    public const int MinHum = 10;

    /// <summary>Plus grande humidité vue par le modèle (%).</summary>
    public const int MaxHum = 95;
}
