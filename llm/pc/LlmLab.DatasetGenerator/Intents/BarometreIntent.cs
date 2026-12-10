namespace LlmLab.DatasetGenerator.Intents;

/// <summary>
/// Le baromètre : « le temps va-t-il changer ? ». Champ : <c>tendance</c>, l'évolution de la
/// pression de l'air sur les trois dernières heures.
/// </summary>
/// <remarks>
/// La carte mesure la pression avec son capteur d'ambiance et en tire une tendance. C'est la
/// seule prévision qui ne demande pas de réseau : une pression qui baisse annonce une
/// dégradation, une pression qui monte une amélioration.
/// <para>
/// Cinq mots, du plus mauvais présage au meilleur : <c>chute</c> (baisse rapide), <c>baisse</c>,
/// <c>stable</c>, <c>hausse</c>, <c>bond</c> (hausse rapide). Un seul mot à chaque fois : la valeur
/// d'un champ n'accepte ni espace ni tiret bas.
/// </para>
/// <para>
/// La situation est le mot lui-même, sans seuil numérique : les seuils sont appliqués par la
/// carte, avant la demande. Les phrases ne citent aucun nombre, et restent prudentes : un
/// baromètre indique une probabilité à quelques heures, il se trompe parfois.
/// </para>
/// <para>
/// Comme <c>aerer</c> et les prévisions, cette intention n'existe qu'en mode agent.
/// </para>
/// </remarks>
public sealed class BarometreIntent : IIntent
{
    /// <summary>Les cinq tendances, de la baisse rapide à la hausse rapide.</summary>
    internal static readonly IReadOnlyList<string> Tendencies = ["chute", "baisse", "stable", "hausse", "bond"];

    /// <inheritdoc />
    public string Name => "barometre";

    /// <inheritdoc />
    public IReadOnlyList<string> Situations => Tendencies;

    /// <inheritdoc />
    public Scenario Draw(Random random)
    {
        Field[] fields = [new("tendance", Dice.Pick(random, Tendencies))];
        return new Scenario(Classify(fields), fields);
    }

    /// <inheritdoc />
    public string Classify(IReadOnlyList<Field> fields) => fields.Text("tendance");
}
