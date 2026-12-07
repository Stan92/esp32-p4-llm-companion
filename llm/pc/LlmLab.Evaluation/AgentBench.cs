using System.Globalization;
using LlmLab.Agent;
using LlmLab.DatasetGenerator;
using LlmLab.DatasetGenerator.Agent;

namespace LlmLab.Evaluation;

/// <summary>Un cas de test du mode agent : une demande, et ce que le modèle devrait faire.</summary>
/// <param name="Request">La demande donnée au modèle.</param>
/// <param name="ExpectedTurns">Les appels attendus, dans l'ordre, avec les résultats que les faux outils rendront.</param>
/// <param name="CanonicalInput">
/// La même situation écrite à la façon du module 2 (toutes les valeurs dans l'entrée) : c'est
/// elle que reçoit le juge des phrases.
/// </param>
public sealed record AgentCase(string Request, IReadOnlyList<ToolTurn> ExpectedTurns, string CanonicalInput)
{
    /// <summary>La partie de la ligne qui précède la phrase : identifie le cas.</summary>
    public string Key => AgentFormat.FormatLine(Request, ExpectedTurns, string.Empty).TrimEnd();
}

/// <summary>Ce qu'a fait le modèle sur un cas, et les quatre jugements portés dessus.</summary>
/// <param name="Case">Le cas.</param>
/// <param name="Answer">La réponse de l'orchestrateur.</param>
/// <param name="CallsWellFormed"><c>true</c> si tous les appels écrits étaient exécutables (nom connu, forme correcte).</param>
/// <param name="ToolChoiceCorrect"><c>true</c> si les outils appelés sont exactement ceux attendus, dans l'ordre.</param>
/// <param name="ArgumentsCorrect"><c>true</c> si chaque argument est celui attendu (ex. <c>25</c> pour <c>min=25</c>).</param>
/// <param name="Judgment">Le verdict sur la phrase finale ; <c>null</c> si le modèle n'en a écrit aucune.</param>
public sealed record AgentCaseResult(
    AgentCase Case,
    AgentAnswer Answer,
    bool CallsWellFormed,
    bool ToolChoiceCorrect,
    bool ArgumentsCorrect,
    Judgment? Judgment)
{
    /// <summary><c>true</c> si la phrase finale est juste (existe et correspond à la situation).</summary>
    public bool PhraseValid => Judgment?.Verdict == Verdict.Valid;

    /// <summary>Tout est bon : les bons outils, les bons arguments, la bonne phrase.</summary>
    public bool FullyCorrect => ToolChoiceCorrect && ArgumentsCorrect && PhraseValid;
}

/// <summary>
/// Le banc du mode agent (étape 6 du module 4) : fait tourner la boucle complète avec de FAUX
/// outils et juge séparément le choix d'outil, les arguments, la forme des appels et la phrase.
/// </summary>
/// <remarks>
/// Les faux outils rendent les valeurs écrites dans le jeu de test : on sait donc exactement ce
/// que le modèle a reçu, et la phrase peut être jugée par la même règle <c>Classify</c> que
/// celle qui a fabriqué les données.
/// </remarks>
public static class AgentBench
{
    /// <summary>Lit les cas d'un fichier du mode agent, sans doublon (la phrase attendue ne compte pas).</summary>
    public static IReadOnlyList<AgentCase> ReadCases(IEnumerable<string> lines)
    {
        var cases = new List<AgentCase>();
        var seen = new HashSet<string>();

        foreach (string line in lines)
        {
            if (line.Length == 0)
            {
                continue;
            }

            (string request, IReadOnlyList<ToolTurn> turns, _) = AgentFormat.ParseLine(line);
            (string intent, IReadOnlyList<Field> requestFields) = ExampleFormat.ParseInput(request);

            // Toutes les valeurs de la situation : celles de la demande, puis celles des outils.
            List<Field> all = [.. requestFields, .. turns.SelectMany(turn => AgentFormat.ParseResult(turn.Result))];
            var agentCase = new AgentCase(request, turns, ExampleFormat.FormatInput(intent, all));

            if (seen.Add(agentCase.Key))
            {
                cases.Add(agentCase);
            }
        }

        return cases;
    }

    /// <summary>Évalue un cas.</summary>
    /// <param name="agentCase">Le cas.</param>
    /// <param name="session">La session avec le modèle (réutilisée d'un cas à l'autre).</param>
    /// <param name="judge">Le juge des phrases.</param>
    /// <param name="maxTokensPerStep">Limite de tokens par tour d'écriture du modèle.</param>
    public static AgentCaseResult Evaluate(AgentCase agentCase, ITextSession session, ResponseJudge judge, int maxTokensPerStep = 96)
    {
        var runtime = new AgentRuntime(session, BuildFakeTools(agentCase), maxCalls: 3, maxTokensPerStep);
        AgentAnswer answer = runtime.Run(agentCase.Request);

        // 1. Les appels étaient-ils exécutables ? L'orchestrateur s'arrête au premier qui ne l'est pas.
        bool wellFormed = !answer.Problem.StartsWith("appel d'outil mal écrit", StringComparison.Ordinal)
            && !answer.Problem.StartsWith("outil inconnu", StringComparison.Ordinal);

        // 2. Les bons outils, dans le bon ordre, ni trop ni trop peu ?
        bool toolChoice = answer.Turns.Select(turn => turn.Call.Name)
            .SequenceEqual(agentCase.ExpectedTurns.Select(turn => turn.Call.Name));

        // 3. Les bons arguments ? (N'a de sens que si les outils sont les bons.)
        bool arguments = toolChoice && answer.Turns.Select(turn => turn.Call.Argument)
            .SequenceEqual(agentCase.ExpectedTurns.Select(turn => turn.Call.Argument));

        // 4. La phrase. Elle est jugée même si l'orchestrateur l'a refusée (chiffre inventé…) :
        //    le juge dira pourquoi. Sans phrase du tout, pas de verdict.
        Judgment? judgment = answer.Phrase.Length == 0
            ? null
            : judge.Judge(agentCase.CanonicalInput, answer.Phrase, finished: true);

        return new AgentCaseResult(agentCase, answer, wellFormed, toolChoice, arguments, judgment);
    }

    /// <summary>
    /// Fabrique les faux outils d'un cas. Chaque outil du catalogue existe, même s'il n'est pas
    /// attendu : si le modèle l'appelle à tort, l'appel réussit et c'est le « choix d'outil »
    /// qui sera compté faux, pas la forme.
    /// </summary>
    private static List<ITool> BuildFakeTools(AgentCase agentCase)
    {
        IReadOnlyList<Field> known = ExampleFormat.ParseInput(agentCase.CanonicalInput).Fields;
        var tools = new List<ITool>();

        foreach (ToolSpec spec in ToolCatalog.All)
        {
            ToolTurn? expected = agentCase.ExpectedTurns.FirstOrDefault(turn => turn.Call.Name == spec.Name);

            // Outil attendu : le résultat écrit dans le jeu de test. Outil non attendu : les
            // valeurs de la situation qu'il aurait rendues (elles sont déjà dans la demande), ou « ok ».
            string result = expected?.Result
                ?? AgentFormat.FormatResult([.. spec.ResultFields
                    .Where(name => known.Any(field => field.Name == name))
                    .Select(name => known.First(field => field.Name == name))]);

            tools.Add(new FakeTool(spec.Name, result));
        }

        return tools;
    }

    /// <summary>Écrit le rapport dans la console.</summary>
    /// <param name="results">Les résultats, un par cas.</param>
    /// <param name="shownErrors">Nombre d'erreurs détaillées à afficher.</param>
    /// <returns><c>true</c> si les critères du module 4 sont atteints (95 % pour le choix d'outil et pour la phrase).</returns>
    public static bool PrintReport(IReadOnlyList<AgentCaseResult> results, int shownErrors)
    {
        var french = CultureInfo.GetCultureInfo("fr-FR");
        int total = results.Count;

        string Share(int count, int outOf) => outOf == 0 ? "—" : (count / (double)outOf).ToString("P1", french);
        void Line(string label, int count) => Console.WriteLine($"{label,-34} {count,6} / {total,-6} {Share(count, total),8}");

        Console.WriteLine("Critère                             Réussis            Part");
        Line("Appels bien formés", results.Count(result => result.CallsWellFormed));
        Line("Choix d'outil correct", results.Count(result => result.ToolChoiceCorrect));
        Line("Arguments corrects", results.Count(result => result.ArgumentsCorrect));
        Line("Phrase finale valide", results.Count(result => result.PhraseValid));
        Line("Tout correct", results.Count(result => result.FullyCorrect));
        Console.WriteLine();

        Console.WriteLine("Appels attendus      Cas   Choix d'outil   Phrase valide   Tout correct");
        foreach (var group in results.GroupBy(result => result.Case.ExpectedTurns.Count).OrderBy(group => group.Key))
        {
            int count = group.Count();
            Console.WriteLine($"{group.Key,-16} {count,7} {Share(group.Count(result => result.ToolChoiceCorrect), count),15} "
                + $"{Share(group.Count(result => result.PhraseValid), count),15} {Share(group.Count(result => result.FullyCorrect), count),14}");
        }

        Console.WriteLine();
        Console.WriteLine("Intention            Cas   Choix d'outil   Phrase valide   Tout correct");
        foreach (var group in results.GroupBy(result => ExampleFormat.ParseInput(result.Case.Request).Intent))
        {
            int count = group.Count();
            Console.WriteLine($"{group.Key,-16} {count,7} {Share(group.Count(result => result.ToolChoiceCorrect), count),15} "
                + $"{Share(group.Count(result => result.PhraseValid), count),15} {Share(group.Count(result => result.FullyCorrect), count),14}");
        }

        List<AgentCaseResult> errors = [.. results.Where(result => !result.FullyCorrect)];
        if (errors.Count > 0 && shownErrors > 0)
        {
            Console.WriteLine();
            Console.WriteLine($"Erreurs ({Math.Min(shownErrors, errors.Count)} sur {errors.Count}) :");
            foreach (AgentCaseResult error in errors.Take(shownErrors))
            {
                Console.WriteLine($"  attendu : {error.Case.Key}");
                Console.WriteLine($"  obtenu  : {AgentFormat.FormatLine(error.Case.Request, error.Answer.Turns, error.Answer.Phrase)}");
                string reason = !error.ToolChoiceCorrect ? "choix d'outil"
                    : !error.ArgumentsCorrect ? "argument"
                    : error.Judgment is null ? "pas de phrase"
                    : $"phrase, attendu [{error.Judgment.ExpectedSituation}] : {error.Judgment.Detail}";
                Console.WriteLine($"      {reason}{(error.Answer.Problem.Length > 0 ? " ; " + error.Answer.Problem : string.Empty)}");
            }
        }

        const double required = 0.95;
        bool passed = total > 0
            && results.Count(result => result.ToolChoiceCorrect) >= required * total
            && results.Count(result => result.PhraseValid) >= required * total;
        Console.WriteLine();
        Console.WriteLine($"Résultat    : choix d'outil {Share(results.Count(result => result.ToolChoiceCorrect), total)}, "
            + $"phrases valides {Share(results.Count(result => result.PhraseValid), total)}, "
            + $"critères de 95 % {(passed ? "ATTEINTS" : "NON ATTEINTS")}");
        return passed;
    }
}
