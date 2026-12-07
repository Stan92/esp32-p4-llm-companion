namespace LlmLab.DatasetGenerator.Intents;

/// <summary>La météo extérieure, partagée par les intentions <c>meteo</c> et <c>sortie</c>.</summary>
internal static class Weather
{
    /// <summary>Valeurs possibles du champ <c>meteo</c>. Le firmware devra traduire sa source météo vers ces six mots.</summary>
    public static readonly IReadOnlyList<string> Kinds = ["soleil", "nuages", "pluie", "neige", "orage", "brouillard"];

    /// <summary>Plus petite température extérieure vue par le modèle (degrés).</summary>
    public const int MinTempExt = -20;

    /// <summary>Plus grande température extérieure vue par le modèle (degrés).</summary>
    public const int MaxTempExt = 45;

    /// <summary>Tire un temps et une température extérieure cohérents entre eux.</summary>
    public static (string Meteo, int TempExt) Draw(Random random)
    {
        string meteo = Dice.Pick(random, Kinds);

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
            _ => Dice.Between(random, MinTempExt, MaxTempExt),
        };

        return (meteo, tempExt);
    }
}
