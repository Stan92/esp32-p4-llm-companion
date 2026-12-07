namespace LlmLab.DatasetGenerator.Intents;

/// <summary>
/// Le temps de demain. Champs : <c>demain</c> (un des six mots de <see cref="Weather.Kinds"/>),
/// <c>temp_min</c> et <c>temp_max</c> (les températures extrêmes de la journée).
/// </summary>
/// <remarks>
/// Ajoutée avec la tuile « Prévisions » (module 5) pour que le modèle commente ce que le code
/// dessine. Comme <c>aerer</c>, elle n'est PAS dans <see cref="IntentCatalog.All"/> : le corpus
/// du module 2, verrouillé par un test, ne change pas.
/// <para>
/// La situation ne dépend que du mot <c>demain</c>, sans aucun seuil numérique : c'est le cas le
/// plus facile à apprendre pour un petit modèle. Les deux températures ne servent qu'aux marqueurs.
/// </para>
/// <para>
/// Le champ s'appelle <c>demain</c> et non <c>meteo</c> : le modèle ne doit pas confondre le temps
/// qu'il fait (présent : « il pleut ») avec celui qu'il fera (futur : « il pleuvra »).
/// </para>
/// </remarks>
public sealed class PrevisionIntent : IIntent
{
    /// <summary>Plus petit écart tiré entre la température minimale et la maximale (degrés).</summary>
    internal const int MinSpread = 2;

    /// <summary>Plus grand écart tiré entre la température minimale et la maximale (degrés).</summary>
    internal const int MaxSpread = 12;

    /// <inheritdoc />
    public string Name => "prevision";

    /// <inheritdoc />
    public IReadOnlyList<string> Situations => Weather.Kinds;

    /// <inheritdoc />
    public Scenario Draw(Random random)
    {
        // Le temps et la température maximale sont tirés ensemble, avec les mêmes bornes que la
        // météo du moment (pas de neige à 35 degrés). La minimale est plus basse de 2 à 12 degrés,
        // sans descendre sous la plus petite température que le modèle connaît.
        (string kind, int tempMax) = Weather.Draw(random);
        int tempMin = Math.Max(Weather.MinTempExt, tempMax - Dice.Between(random, MinSpread, MaxSpread));

        Field[] fields = [new("demain", kind), new("temp_min", tempMin), new("temp_max", tempMax)];
        return new Scenario(Classify(fields), fields);
    }

    /// <inheritdoc />
    public string Classify(IReadOnlyList<Field> fields) => fields.Text("demain");
}

/// <summary>
/// « Faut-il un parapluie aujourd'hui ? » Champ : <c>risque</c>, la plus forte probabilité de
/// pluie des prochaines heures, de 0 à 100.
/// </summary>
/// <remarks>
/// Trois réponses, selon deux seuils. Comme <c>aerer</c> et <c>prevision</c>, cette intention
/// n'existe qu'en mode agent.
/// </remarks>
public sealed class ParapluieIntent : IIntent
{
    /// <summary>En dessous de ce risque (%), on dit qu'il ne pleuvra pas.</summary>
    internal const int UncertainFrom = 30;

    /// <summary>À partir de ce risque (%), on conseille le parapluie.</summary>
    internal const int LikelyFrom = 60;

    /// <inheritdoc />
    public string Name => "parapluie";

    /// <inheritdoc />
    public IReadOnlyList<string> Situations { get; } = ["sec", "incertain", "pluie"];

    /// <inheritdoc />
    public Scenario Draw(Random random)
    {
        Field[] fields = [new("risque", Dice.Between(random, 0, 100))];
        return new Scenario(Classify(fields), fields);
    }

    /// <inheritdoc />
    public string Classify(IReadOnlyList<Field> fields) => Classify(fields.Int("risque"));

    /// <summary>La règle, isolée pour être testée seule.</summary>
    public static string Classify(int risque) =>
        risque >= LikelyFrom ? "pluie" : risque >= UncertainFrom ? "incertain" : "sec";
}
