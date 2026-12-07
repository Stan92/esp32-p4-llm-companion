using LlmLab.DatasetGenerator;
using LlmLab.DatasetGenerator.Intents;

namespace LlmLab.Evaluation;

/// <summary>Le résultat du contrôle d'une réponse, du plus grave au meilleur.</summary>
public enum Verdict
{
    /// <summary>La réponse enfreint une règle de forme : chiffre, marqueur interdit, phrase non terminée…</summary>
    InvalidFormat,

    /// <summary>La forme est correcte, mais la phrase n'existe dans aucun gabarit de l'intention :
    /// le modèle l'a inventée ou a mélangé deux phrases. À relire par un humain.</summary>
    UnknownPhrase,

    /// <summary>Phrase connue et bien formée, mais qui correspond à une AUTRE situation
    /// (par exemple « tu peux sortir tranquille » alors qu'il fait 37 degrés).</summary>
    WrongSituation,

    /// <summary>Phrase bien formée et qui correspond à la situation attendue.</summary>
    Valid,
}

/// <summary>Le jugement rendu sur une réponse.</summary>
/// <param name="Verdict">Le résultat.</param>
/// <param name="Intent">Intention lue dans l'entrée.</param>
/// <param name="ExpectedSituation">Situation que la règle de l'intention attendait.</param>
/// <param name="Detail">Explication courte quand la réponse n'est pas valide ; vide sinon.</param>
public sealed record Judgment(Verdict Verdict, string Intent, string ExpectedSituation, string Detail);

/// <summary>
/// Juge une réponse du modèle. Trois contrôles, dans l'ordre :
/// la forme, l'existence de la phrase, puis l'accord entre la phrase et la situation.
/// </summary>
/// <remarks>
/// Cette classe ne connaît pas le modèle : elle reçoit deux chaînes. On peut donc la tester
/// avec des réponses écrites à la main, sans charger de poids.
/// </remarks>
public sealed class ResponseJudge
{
    private readonly Dictionary<string, IIntent> _intents;
    private readonly PhraseIndex _index;

    /// <summary>Crée un juge pour ces intentions.</summary>
    public ResponseJudge(IReadOnlyList<IIntent> intents, PhraseIndex index)
    {
        _intents = intents.ToDictionary(intent => intent.Name);
        _index = index;
    }

    /// <summary>Juge une réponse.</summary>
    /// <param name="input">Entrée donnée au modèle, ex. <c>&lt;intent=sortie;meteo=pluie;temp_ext=9&gt;</c>.</param>
    /// <param name="output">Phrase écrite par le modèle, sans l'entrée.</param>
    /// <param name="finished"><c>true</c> si le modèle a terminé de lui-même (token BOS) ;
    /// <c>false</c> s'il a fallu le couper à la longueur maximale.</param>
    /// <exception cref="FormatException">L'entrée elle-même est mal formée ou son intention est inconnue.</exception>
    public Judgment Judge(string input, string output, bool finished)
    {
        (string intentName, IReadOnlyList<Field> fields) = ExampleFormat.ParseInput(input);
        if (!_intents.TryGetValue(intentName, out IIntent? intent))
        {
            throw new FormatException($"Intention inconnue : « {intentName} ».");
        }

        // Ce que le modèle AURAIT DÛ répondre : la même règle que celle du générateur.
        string expected = intent.Classify(fields);

        // 1. La forme.
        if (!finished)
        {
            return new Judgment(Verdict.InvalidFormat, intentName, expected, "ne s'arrête pas (longueur maximale atteinte)");
        }

        if (output.Length == 0)
        {
            return new Judgment(Verdict.InvalidFormat, intentName, expected, "réponse vide");
        }

        var scenario = new Scenario(expected, fields);
        string? problem = Markers.FindProblem(output, DatasetBuilder.AllowedMarkers(scenario));
        if (problem is not null)
        {
            return new Judgment(Verdict.InvalidFormat, intentName, expected, problem);
        }

        // 2. La phrase existe-t-elle ?
        IReadOnlySet<string>? situations = _index.SituationsOf(intentName, output);
        if (situations is null)
        {
            return new Judgment(Verdict.UnknownPhrase, intentName, expected, "phrase absente des gabarits");
        }

        // 3. Correspond-elle à la situation ?
        if (!situations.Contains(expected))
        {
            string got = string.Join(", ", situations.Order(StringComparer.Ordinal));
            return new Judgment(Verdict.WrongSituation, intentName, expected, $"phrase de [{got}]");
        }

        return new Judgment(Verdict.Valid, intentName, expected, string.Empty);
    }
}
