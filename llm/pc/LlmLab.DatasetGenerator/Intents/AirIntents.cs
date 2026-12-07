namespace LlmLab.DatasetGenerator.Intents;

// Les intentions de la qualité de l'air : ce que le compagnon dit des mesures du capteur
// (température, humidité, niveau de composés organiques volatils).

/// <summary>État de l'air : on décrit, sans conseiller. Champs : <c>temp</c>, <c>hum</c>, <c>cov</c>.</summary>
public sealed class AirEtatIntent : IIntent
{
    /// <inheritdoc />
    public string Name => "air_etat";

    /// <inheritdoc />
    public IReadOnlyList<string> Situations { get; } = ["bon", "moyen", "mauvais"];

    /// <inheritdoc />
    public Scenario Draw(Random random)
    {
        // L'ordre des tirages fait partie du résultat : le changer changerait tout le jeu de
        // données pour une même graine. Le niveau de COV est donc tiré en premier, comme à l'origine.
        string cov = Dice.Pick(random, Air.CovLevels);
        Field[] fields = [new("temp", Air.DrawTemp(random)), new("hum", Air.DrawHum(random)), new("cov", cov)];
        return new Scenario(Classify(fields), fields);
    }

    /// <inheritdoc />
    public string Classify(IReadOnlyList<Field> fields) => fields.Text("cov") switch
    {
        "bas" => "bon",
        "moyen" => "moyen",
        _ => "mauvais",
    };
}

/// <summary>
/// Conseil sur l'air : UNE recommandation à partir de trois mesures. Champs : <c>temp</c>, <c>hum</c>, <c>cov</c>.
/// </summary>
/// <remarks>
/// C'est l'intention la plus difficile pour le modèle : il doit apprendre un ordre de priorité.
/// L'air chargé passe avant tout, puis l'humidité, puis la température.
/// </remarks>
public sealed class AirConseilIntent : IIntent
{
    /// <inheritdoc />
    public string Name => "air_conseil";

    /// <inheritdoc />
    public IReadOnlyList<string> Situations { get; } =
        ["chaud_charge", "charge", "sec", "humide", "chaud", "froid", "rien"];

    /// <inheritdoc />
    public Scenario Draw(Random random)
    {
        int temp = Air.DrawTemp(random);
        int hum = Air.DrawHum(random);
        string cov = Dice.Pick(random, Air.CovLevels);

        Field[] fields = [new("temp", temp), new("hum", hum), new("cov", cov)];
        return new Scenario(Classify(fields), fields);
    }

    /// <inheritdoc />
    public string Classify(IReadOnlyList<Field> fields) =>
        Classify(fields.Int("temp"), fields.Int("hum"), fields.Text("cov"));

    /// <summary>La règle de priorité, isolée pour être testée seule.</summary>
    public static string Classify(int temp, int hum, string cov)
    {
        if (cov == "haut")
        {
            return temp >= Air.HotFrom ? "chaud_charge" : "charge";
        }

        if (hum < Air.DryBelow)
        {
            return "sec";
        }

        if (hum > Air.HumidAbove)
        {
            return "humide";
        }

        if (temp >= Air.HotFrom)
        {
            return "chaud";
        }

        return temp <= Air.ColdUpTo ? "froid" : "rien";
    }
}

/// <summary>Ressenti de confort : un constat sur la température et l'humidité. Champs : <c>temp</c>, <c>hum</c>.</summary>
public sealed class ConfortIntent : IIntent
{
    /// <inheritdoc />
    public string Name => "confort";

    /// <inheritdoc />
    public IReadOnlyList<string> Situations { get; } = ["chaud", "froid", "sec", "humide", "confortable"];

    /// <inheritdoc />
    public Scenario Draw(Random random)
    {
        int temp = Air.DrawTemp(random);
        int hum = Air.DrawHum(random);
        Field[] fields = [new("temp", temp), new("hum", hum)];
        return new Scenario(Classify(fields), fields);
    }

    /// <inheritdoc />
    public string Classify(IReadOnlyList<Field> fields) => Classify(fields.Int("temp"), fields.Int("hum"));

    /// <summary>Ici la température passe avant l'humidité (c'est elle qu'on ressent d'abord).</summary>
    public static string Classify(int temp, int hum)
    {
        if (temp >= Air.HotFrom)
        {
            return "chaud";
        }

        if (temp <= Air.ColdUpTo)
        {
            return "froid";
        }

        if (hum < Air.DryBelow)
        {
            return "sec";
        }

        return hum > Air.HumidAbove ? "humide" : "confortable";
    }
}
