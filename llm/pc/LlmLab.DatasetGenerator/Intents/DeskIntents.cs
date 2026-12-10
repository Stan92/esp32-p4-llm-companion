namespace LlmLab.DatasetGenerator.Intents;

// Les intentions de l'assistant de bureau : Pomodoro et météo.
// Chaque classe suit le même plan : tirer des valeurs, puis choisir la situation.

/// <summary>Démarrage d'un Pomodoro. Champs : <c>min</c> (durée), <c>pomodoros</c> (déjà faits aujourd'hui).</summary>
public sealed class PomodoroStartIntent : IIntent
{
    /// <summary>À partir de ce nombre de Pomodoros déjà faits, le compagnon salue l'endurance.</summary>
    internal const int ManyFrom = 4;

    /// <inheritdoc />
    public string Name => "pomodoro_start";

    /// <inheritdoc />
    public IReadOnlyList<string> Situations { get; } = ["premier", "suite", "beaucoup"];

    /// <inheritdoc />
    public Scenario Draw(Random random)
    {
        Field[] fields = [new("min", Dice.Stepped(random, 15, 60, 5)), new("pomodoros", Dice.Between(random, 0, 10))];
        return new Scenario(Classify(fields), fields);
    }

    /// <inheritdoc />
    // « switch » sur des conditions : la première branche vraie gagne.
    public string Classify(IReadOnlyList<Field> fields) => fields.Int("pomodoros") switch
    {
        0 => "premier",
        < ManyFrom => "suite",
        _ => "beaucoup",
    };
}

/// <summary>
/// Arrêt d'un Pomodoro. Champs : <c>raison</c> (<c>fin</c> ou <c>abandon</c>), <c>pomodoros</c> (terminés
/// aujourd'hui) et, si le Pomodoro est allé au bout, <c>pause</c> (durée de la pause proposée).
/// </summary>
public sealed class PomodoroStopIntent : IIntent
{
    /// <inheritdoc />
    public string Name => "pomodoro_stop";

    /// <inheritdoc />
    public IReadOnlyList<string> Situations { get; } = ["fin", "fin_beaucoup", "abandon"];

    /// <inheritdoc />
    public Scenario Draw(Random random)
    {
        // Trois fins normales pour un abandon : le cas courant doit être le plus représenté.
        bool finished = random.Next(4) != 0;
        Field[] fields = finished
            ? [new("raison", "fin"), new("pomodoros", Dice.Between(random, 1, 10)), // au moins 1 : celui qui vient de finir
               new("pause", Dice.Stepped(random, 5, 30, 5))]
            : [new("raison", "abandon"), new("pomodoros", Dice.Between(random, 0, 10))];

        return new Scenario(Classify(fields), fields);
    }

    /// <inheritdoc />
    public string Classify(IReadOnlyList<Field> fields)
    {
        if (fields.Text("raison") == "abandon")
        {
            return "abandon";
        }

        return fields.Int("pomodoros") >= PomodoroStartIntent.ManyFrom ? "fin_beaucoup" : "fin";
    }
}

/// <summary>Annonce de la météo. Champs : <c>meteo</c>, <c>temp_ext</c>. La situation est le type de temps.</summary>
public sealed class MeteoIntent : IIntent
{
    /// <inheritdoc />
    public string Name => "meteo";

    /// <inheritdoc />
    public IReadOnlyList<string> Situations => Weather.NowKinds;

    /// <inheritdoc />
    public Scenario Draw(Random random)
    {
        (string meteo, int tempExt) = Weather.DrawNow(random);
        Field[] fields = [new("meteo", meteo), new("temp_ext", tempExt)];
        return new Scenario(Classify(fields), fields);
    }

    /// <inheritdoc />
    public string Classify(IReadOnlyList<Field> fields) => fields.Text("meteo");
}

/// <summary>
/// Conseil avant de sortir. Champs : <c>meteo</c>, <c>temp_ext</c>. Ici le modèle doit COMBINER
/// les deux : le type de temps passe d'abord, sinon c'est la température qui décide.
/// </summary>
public sealed class SortieIntent : IIntent
{
    /// <summary>Jusqu'à cette température extérieure (degrés), on conseille de se couvrir.</summary>
    internal const int ColdUpTo = 5;

    /// <summary>À partir de cette température extérieure (degrés), on parle de chaleur.</summary>
    internal const int HotFrom = 28;

    /// <inheritdoc />
    public string Name => "sortie";

    /// <inheritdoc />
    public IReadOnlyList<string> Situations { get; } =
        ["pluie", "neige", "orage", "brouillard", "froid", "chaud", "doux"];

    /// <inheritdoc />
    public Scenario Draw(Random random)
    {
        (string meteo, int tempExt) = Weather.DrawNow(random);
        Field[] fields = [new("meteo", meteo), new("temp_ext", tempExt)];
        return new Scenario(Classify(fields), fields);
    }

    /// <inheritdoc />
    public string Classify(IReadOnlyList<Field> fields)
    {
        string meteo = fields.Text("meteo");
        int tempExt = fields.Int("temp_ext");

        // « when » ajoute une condition à une branche. L'ordre des branches fixe la priorité.
        return meteo switch
        {
            "pluie" or "neige" or "orage" or "brouillard" => meteo,
            _ when tempExt <= ColdUpTo => "froid",
            _ when tempExt >= HotFrom => "chaud",
            _ => "doux",
        };
    }
}
