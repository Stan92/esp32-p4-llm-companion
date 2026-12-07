using LlmLab.DatasetGenerator;
using LlmLab.DatasetGenerator.Agent;

namespace LlmLab.Agent;

/// <summary>Le résultat d'un échange complet avec l'agent.</summary>
/// <param name="Success"><c>true</c> si une phrase affichable a été produite.</param>
/// <param name="Text">La phrase finale, marqueurs remplacés ; vide en cas d'échec.</param>
/// <param name="Phrase">La phrase telle que le modèle l'a écrite, avec ses marqueurs (utile au banc d'évaluation).</param>
/// <param name="Turns">Les outils appelés et leurs résultats, dans l'ordre.</param>
/// <param name="Fields">Toutes les valeurs connues à la fin : celles de la demande, puis celles des outils.</param>
/// <param name="Problem">La raison de l'échec ; vide en cas de succès.</param>
public sealed record AgentAnswer(
    bool Success,
    string Text,
    string Phrase,
    IReadOnlyList<ToolTurn> Turns,
    IReadOnlyList<Field> Fields,
    string Problem);

/// <summary>
/// L'orchestrateur : la boucle qui fait d'un modèle de langage un AGENT.
/// </summary>
/// <remarks>
/// Un modèle ne sait qu'écrire du texte. Il ne peut ni lire un capteur ni lancer un Pomodoro.
/// L'orchestrateur lui prête des mains :
/// <code>
/// répéter :
///     laisser le modèle écrire
///     s'il a écrit un appel d'outil → exécuter l'outil, écrire le résultat à la suite
///     sinon → c'est la réponse : on s'arrête
/// </code>
/// C'est exactement la boucle des grands agents ; seule la taille change.
/// <para>
/// Le modèle DÉCIDE (appeler un outil ou non, lequel) ; le code EXÉCUTE et VÉRIFIE (outil connu,
/// nombre d'appels limité, résultat bien formé, phrase sans chiffre inventé).
/// </para>
/// </remarks>
/// <param name="session">La session avec le modèle (une vraie, ou une fausse pour les tests).</param>
/// <param name="tools">Les outils disponibles.</param>
/// <param name="maxCalls">Nombre maximal d'appels d'outils par demande : le garde-fou contre un modèle qui boucle.</param>
/// <param name="maxTokensPerStep">Nombre maximal de tokens que le modèle peut écrire d'une traite.</param>
public sealed class AgentRuntime(ITextSession session, IEnumerable<ITool> tools, int maxCalls = 3, int maxTokensPerStep = 96)
{
    // Les outils rangés par nom, pour les retrouver quand le modèle les appelle.
    private readonly Dictionary<string, ITool> _tools = tools.ToDictionary(tool => tool.Name);

    /// <summary>Traite une demande de bout en bout.</summary>
    /// <param name="request">La demande, ex. <c>&lt;intent=sortie&gt;</c> ou <c>&lt;intent=pomodoro_start;min=25&gt;</c>.</param>
    public AgentAnswer Run(string request)
    {
        var turns = new List<ToolTurn>();
        var fields = new List<Field>();

        // Les valeurs données dans la demande servent déjà à remplacer des marqueurs (ex. <MIN>).
        try
        {
            fields.AddRange(ExampleFormat.ParseInput(request).Fields);
        }
        catch (FormatException)
        {
            return Fail("demande mal formée");
        }

        session.Start(request);

        while (true)
        {
            Generation generation = session.Generate(maxTokensPerStep);

            switch (generation.Reason)
            {
                case StopReason.EndOfText:
                    return Finish(generation.Text);

                case StopReason.MaxTokens:
                    return Fail("réponse coupée : limite de tokens atteinte");

                case StopReason.ContextFull:
                    return Fail("contexte du modèle plein");
            }

            // ---- Le modèle a écrit <call>…<result> : il demande un outil ---------------------
            if (turns.Count >= maxCalls)
            {
                return Fail($"plus de {maxCalls} appels d'outils pour une demande");
            }

            // Le texte doit être « <call>nom(argument) », sans rien devant.
            ToolCall? call = generation.Text.StartsWith(AgentFormat.CallTag, StringComparison.Ordinal)
                ? AgentFormat.ParseCall(generation.Text[AgentFormat.CallTag.Length..])
                : null;
            if (call is null)
            {
                return Fail($"appel d'outil mal écrit : « {generation.Text} »");
            }

            if (!_tools.TryGetValue(call.Name, out ITool? tool))
            {
                return Fail($"outil inconnu : {call.Name}");
            }

            string result = tool.Execute(call.Argument);

            // Le résultat va être écrit dans le contexte du modèle : on vérifie sa forme AVANT.
            // Un outil qui rendrait « <intent=… » ou un texte libre pourrait dérouter le modèle.
            IReadOnlyList<Field> resultFields;
            try
            {
                resultFields = AgentFormat.ParseResult(result);
            }
            catch (FormatException)
            {
                return Fail($"l'outil {call.Name} a rendu un résultat mal formé : « {result} »");
            }

            turns.Add(new ToolTurn(call, result));
            fields.AddRange(resultFields);

            // Le code écrit le résultat et ferme la balise ; le modèle reprendra à la suite.
            session.Append(result + AgentFormat.ResultEnd);
        }

        // ---- Fonctions locales : elles voient « turns » et « fields » ---------------------------

        AgentAnswer Finish(string generated)
        {
            // Le modèle écrit une espace avant sa phrase (comme dans les données d'entraînement).
            string phrase = generated.TrimStart(' ');
            if (phrase.Length == 0)
            {
                return Fail("le modèle n'a écrit aucune phrase");
            }

            // Dernier contrôle : les marqueurs sont remplacés par les valeurs, et une phrase
            // douteuse (chiffre inventé, marqueur sans valeur) est refusée.
            return MarkerFormatter.TryFormat(phrase, fields, out string text, out string problem)
                ? new AgentAnswer(true, text, phrase, turns, fields, string.Empty)
                : new AgentAnswer(false, string.Empty, phrase, turns, fields, "phrase refusée : " + problem);
        }

        AgentAnswer Fail(string problem) => new(false, string.Empty, string.Empty, turns, fields, problem);
    }
}
