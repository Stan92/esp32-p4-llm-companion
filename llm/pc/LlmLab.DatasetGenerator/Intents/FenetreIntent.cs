namespace LlmLab.DatasetGenerator.Intents;

/// <summary>
/// Le rappel « la fenêtre est restée ouverte ». Champs : <c>depuis</c> (la durée, en un mot) et
/// <c>temp</c> (la température de la pièce à cet instant).
/// </summary>
/// <remarks>
/// C'est la carte qui remarque la fenêtre ouverte, en voyant la température de la pièce chuter,
/// et qui dépose elle-même cette demande : personne ne touche l'écran. Elle le fait deux fois,
/// un quart d'heure après l'ouverture, puis une demi-heure après si rien n'a changé.
/// <para>
/// Deux mots pour <c>depuis</c> : <c>quart</c> et <c>demi</c>. Un mot plutôt qu'un nombre, pour
/// que le modèle n'ait pas à traduire « 15 » en « un quart d'heure » : la situation est le mot
/// lui-même. Le second rappel est plus pressant que le premier.
/// </para>
/// <para>
/// Aucun outil : la carte connaît déjà les deux valeurs au moment où elle dépose la demande,
/// elles sont donc toujours dans la demande. Aucun seuil non plus sur la température, qui est
/// seulement citée (marqueur <c>&lt;TEMP&gt;</c>).
/// </para>
/// <para>
/// Comme <c>aerer</c>, cette intention n'existe qu'en mode agent.
/// </para>
/// </remarks>
public sealed class FenetreIntent : IIntent
{
    /// <summary>Les deux durées : un quart d'heure, une demi-heure.</summary>
    internal static readonly IReadOnlyList<string> Durations = ["quart", "demi"];

    /// <inheritdoc />
    public string Name => "fenetre";

    /// <inheritdoc />
    public IReadOnlyList<string> Situations => Durations;

    /// <inheritdoc />
    public Scenario Draw(Random random)
    {
        Field[] fields = [new("depuis", Dice.Pick(random, Durations)), new("temp", Air.DrawTemp(random))];
        return new Scenario(Classify(fields), fields);
    }

    /// <inheritdoc />
    public string Classify(IReadOnlyList<Field> fields) => fields.Text("depuis");
}
