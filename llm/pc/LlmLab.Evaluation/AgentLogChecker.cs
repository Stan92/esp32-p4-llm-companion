using LlmLab.Agent;
using LlmLab.DatasetGenerator;
using LlmLab.DatasetGenerator.Agent;

namespace LlmLab.Evaluation;

/// <summary>
/// Compare la carte au PC pour l'agent (module 5) : relit les lignes <c>AGENT|…</c> d'un journal
/// de la carte et rejoue chaque échange en C#, avec le même modèle et les mêmes résultats d'outils.
/// </summary>
/// <remarks>
/// Même méthode qu'aux modules 3 et 3 bis : le C# est la référence, le C++ en est la traduction.
/// <para>
/// Forme d'une ligne écrite par le firmware :
/// <c>AGENT|demande|tout l'échange|phrase finale</c>, où « tout l'échange » est la ligne au
/// format du mode agent (demande, appels, résultats, phrase) et où la phrase finale vaut
/// <c>REFUS</c> si la carte a échoué.
/// </para>
/// <para>
/// Les faux outils du PC rendent ce que ceux de la carte ont rendu (lu dans l'échange). Le
/// modèle reçoit donc exactement les mêmes textes des deux côtés, à température 0.
/// </para>
/// <para>
/// Ce qui doit être IDENTIQUE : les outils appelés, leurs arguments, et le texte final calculé
/// à partir de la phrase. La phrase elle-même peut différer : en int8, quand deux variantes
/// d'un gabarit ont presque la même probabilité, la carte et le PC peuvent ne pas choisir la
/// même (constat du module 3). Une phrase différente doit alors être VALIDE.
/// </para>
/// </remarks>
public static class AgentLogChecker
{
    /// <summary>Début des lignes à contrôler.</summary>
    public const string Prefix = "AGENT|";

    /// <summary>Ce que la carte écrit à la place de la phrase finale quand elle échoue.</summary>
    public const string Refused = "REFUS";

    /// <summary>Le bilan d'un contrôle.</summary>
    /// <param name="Lines">Nombre de lignes <c>AGENT|</c> contrôlées.</param>
    /// <param name="SameTools">Échanges où la carte et le PC ont appelé les mêmes outils, avec les mêmes arguments.</param>
    /// <param name="SamePhrase">Échanges où la phrase est identique.</param>
    /// <param name="DifferentButValid">Échanges où la phrase diffère mais reste valide des deux côtés.</param>
    /// <param name="SameFinalText">Échanges où le texte final de la carte est celui que le C# calcule à partir de sa phrase.</param>
    /// <param name="Problems">Une description par anomalie.</param>
    public sealed record Report(
        int Lines, int SameTools, int SamePhrase, int DifferentButValid, int SameFinalText, IReadOnlyList<string> Problems)
    {
        /// <summary><c>true</c> si la carte se comporte comme le PC.</summary>
        public bool Passed => Lines > 0 && Problems.Count == 0;
    }

    /// <summary>Contrôle toutes les lignes <c>AGENT|</c> ; les autres sont ignorées.</summary>
    /// <param name="lines">Lignes du journal de la carte.</param>
    /// <param name="session">Session C# avec le même modèle, à température 0.</param>
    /// <param name="judge">Juge des phrases (intentions du mode agent).</param>
    public static Report Check(IEnumerable<string> lines, ITextSession session, ResponseJudge judge)
    {
        int count = 0, sameTools = 0, samePhrase = 0, differentButValid = 0, sameFinal = 0;
        var problems = new List<string>();

        foreach (string rawLine in lines)
        {
            string line = rawLine.TrimEnd();
            if (!line.StartsWith(Prefix, StringComparison.Ordinal))
            {
                continue;
            }

            count++;
            string[] parts = line.Split('|');
            if (parts.Length != 4)
            {
                problems.Add($"ligne mal formée : {line}");
                continue;
            }

            string request = parts[1], transcript = parts[2], boardFinal = parts[3];

            // 1. Ce que la carte a fait.
            IReadOnlyList<ToolTurn> boardTurns;
            string boardPhrase;
            try
            {
                (_, boardTurns, boardPhrase) = AgentFormat.ParseLine(transcript);
            }
            catch (FormatException)
            {
                problems.Add($"{request} : la carte n'a pas terminé l'échange ({transcript})");
                continue;
            }

            // 2. Le même échange en C#. Les faux outils rendent ce que la carte a reçu ; un outil
            //    que la carte n'a pas appelé rend « ok » (s'il est appelé ici, les outils diffèrent).
            List<ITool> tools = [.. ToolCatalog.All.Select(spec => (ITool)new FakeTool(
                spec.Name,
                boardTurns.FirstOrDefault(turn => turn.Call.Name == spec.Name)?.Result ?? AgentFormat.OkResult))];
            AgentAnswer pc = new AgentRuntime(session, tools).Run(request);

            // 3. Les outils : mêmes noms, mêmes arguments, même ordre.
            bool tools_ = pc.Turns.Select(turn => turn.Call).SequenceEqual(boardTurns.Select(turn => turn.Call));
            if (tools_)
            {
                sameTools++;
            }
            else
            {
                problems.Add($"{request} : outils différents\n      carte : {Calls(boardTurns)}\n      PC    : {Calls(pc.Turns)}");
                continue;   // la suite n'a plus de sens : les deux n'ont pas reçu les mêmes textes
            }

            // 4. La phrase.
            IReadOnlyList<Field> fields =
                [.. ExampleFormat.ParseInput(request).Fields, .. boardTurns.SelectMany(turn => AgentFormat.ParseResult(turn.Result))];
            string canonical = ExampleFormat.FormatInput(ExampleFormat.ParseInput(request).Intent, fields);

            if (pc.Phrase == boardPhrase)
            {
                samePhrase++;
            }
            else
            {
                Judgment board = judge.Judge(canonical, boardPhrase, finished: true);
                Judgment reference = judge.Judge(canonical, pc.Phrase, finished: true);
                if (board.Verdict == Verdict.Valid && reference.Verdict == Verdict.Valid)
                {
                    differentButValid++;
                }
                else
                {
                    problems.Add($"{request} : phrases différentes et pas toutes valides\n"
                        + $"      carte : {boardPhrase} ({board.Verdict} {board.Detail})\n"
                        + $"      PC    : {pc.Phrase} ({reference.Verdict} {reference.Detail})");
                }
            }

            // 5. Le texte final : celui de la carte doit être ce que MarkerFormatter (C#) tire de SA phrase.
            string expectedFinal = MarkerFormatter.TryFormat(boardPhrase, fields, out string text, out _) ? text : Refused;
            if (expectedFinal == boardFinal)
            {
                sameFinal++;
            }
            else
            {
                problems.Add($"{request} : texte final différent\n      carte : {boardFinal}\n      PC    : {expectedFinal}");
            }
        }

        return new Report(count, sameTools, samePhrase, differentButValid, sameFinal, problems);

        static string Calls(IReadOnlyList<ToolTurn> turns) =>
            turns.Count == 0 ? "(aucun)" : string.Join(", ", turns.Select(turn => turn.Call.ToString()));
    }
}
