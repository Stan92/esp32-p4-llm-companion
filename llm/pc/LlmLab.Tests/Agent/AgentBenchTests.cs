using LlmLab.Agent;
using LlmLab.DatasetGenerator;
using LlmLab.DatasetGenerator.Agent;
using LlmLab.Evaluation;
using LlmLab.Tokenizer;
using static LlmLab.Tests.Agent.AgentTestKit;

namespace LlmLab.Tests.Agent;

public class AgentBenchTests
{
    private static readonly PhraseBook Phrases =
        PhraseBook.Load(Path.Combine(AppContext.BaseDirectory, "Templates"));

    private static readonly ResponseJudge Judge =
        new(AgentRecipes.Intents, new PhraseIndex(AgentRecipes.Intents, Phrases));

    // Une vraie phrase de la section [pluie] de sortie.txt, et une de la section [froid].
    private const string RainPhrase = "N'oublie pas ton parapluie, il pleut.";
    private const string ColdPhrase = "Il fait <TEMP_EXT> : couvre-toi bien !";

    private static AgentCase OneToolCase() =>
        Assert.Single(AgentBench.ReadCases(["<intent=sortie><call>get_weather()<result>meteo=pluie;temp_ext=9> " + RainPhrase]));

    [Fact]
    public void ReadCases_IgnoresThePhrase_AndBuildsTheCanonicalInput()
    {
        IReadOnlyList<AgentCase> cases = AgentBench.ReadCases(
        [
            "<intent=sortie><call>get_weather()<result>meteo=pluie;temp_ext=9> Une phrase.",
            "<intent=sortie><call>get_weather()<result>meteo=pluie;temp_ext=9> Une autre phrase.",   // même cas
            "<intent=sortie;meteo=pluie;temp_ext=9> Une phrase.",                                    // autre cas : sans outil
            "",
        ]);

        Assert.Equal(2, cases.Count);
        Assert.Equal("<intent=sortie>", cases[0].Request);
        Assert.Single(cases[0].ExpectedTurns);
        // Toutes les valeurs réunies, comme dans une entrée du module 2.
        Assert.Equal("<intent=sortie;meteo=pluie;temp_ext=9>", cases[0].CanonicalInput);
        Assert.Empty(cases[1].ExpectedTurns);
        Assert.Equal(cases[0].CanonicalInput, cases[1].CanonicalInput);
    }

    [Fact]
    public void Evaluate_RightToolAndRightPhrase_IsFullyCorrect()
    {
        var session = new ScriptedSession(Call("get_weather()"), Phrase(RainPhrase));

        AgentCaseResult result = AgentBench.Evaluate(OneToolCase(), session, Judge);

        Assert.True(result.CallsWellFormed);
        Assert.True(result.ToolChoiceCorrect);
        Assert.True(result.ArgumentsCorrect);
        Assert.True(result.PhraseValid);
        Assert.True(result.FullyCorrect);
        // Le faux outil a rendu les valeurs du jeu de test.
        Assert.Equal(["meteo=pluie;temp_ext=9>"], session.Appended);
    }

    [Fact]
    public void Evaluate_ForgottenTool_IsAWrongToolChoice()
    {
        // Le modèle répond sans avoir demandé la météo.
        AgentCaseResult result = AgentBench.Evaluate(OneToolCase(), new ScriptedSession(Phrase(RainPhrase)), Judge);

        Assert.True(result.CallsWellFormed);
        Assert.False(result.ToolChoiceCorrect);
        Assert.False(result.FullyCorrect);
    }

    [Fact]
    public void Evaluate_UselessToolCall_IsAWrongToolChoice_ButAWellFormedCall()
    {
        // La météo est dans la demande ; le modèle appelle l'outil quand même.
        AgentCase noToolCase = Assert.Single(AgentBench.ReadCases(["<intent=sortie;meteo=pluie;temp_ext=9> " + RainPhrase]));
        var session = new ScriptedSession(Call("get_weather()"), Phrase(RainPhrase));

        AgentCaseResult result = AgentBench.Evaluate(noToolCase, session, Judge);

        Assert.True(result.CallsWellFormed);      // l'appel existe et s'exécute…
        Assert.False(result.ToolChoiceCorrect);   // …mais il ne fallait pas le faire
        Assert.True(result.PhraseValid);
        // L'outil non attendu a rendu les valeurs déjà connues, pas des valeurs inventées.
        Assert.Equal(["meteo=pluie;temp_ext=9>"], session.Appended);
    }

    [Fact]
    public void Evaluate_WrongArgument_IsCountedApart()
    {
        AgentCase pomodoroCase = Assert.Single(AgentBench.ReadCases(
            ["<intent=pomodoro_start;min=25><call>start_pomodoro(25)<result>pomodoros=2> Pomodoro lancé : <MIN>."]));
        var session = new ScriptedSession(Call("start_pomodoro(52)"), Phrase("Pomodoro lancé : <MIN>."));

        AgentCaseResult result = AgentBench.Evaluate(pomodoroCase, session, Judge);

        Assert.True(result.ToolChoiceCorrect);    // le bon outil…
        Assert.False(result.ArgumentsCorrect);    // …avec la mauvaise durée
        Assert.False(result.FullyCorrect);
    }

    [Fact]
    public void Evaluate_MalformedCall_IsNotWellFormed()
    {
        AgentCaseResult result = AgentBench.Evaluate(OneToolCase(), new ScriptedSession(Call("get_wether()")), Judge);

        Assert.False(result.CallsWellFormed);
        Assert.False(result.ToolChoiceCorrect);
        Assert.Null(result.Judgment);             // aucune phrase à juger
    }

    [Fact]
    public void Evaluate_PhraseOfAnotherSituation_IsJudgedWrong()
    {
        // Il pleut, mais le modèle écrit une phrase de la situation « froid ».
        var session = new ScriptedSession(Call("get_weather()"), Phrase(ColdPhrase));

        AgentCaseResult result = AgentBench.Evaluate(OneToolCase(), session, Judge);

        Assert.True(result.ToolChoiceCorrect);
        Assert.False(result.PhraseValid);
        Assert.Equal(Verdict.WrongSituation, result.Judgment!.Verdict);
    }
}

public class AgentTokenizationTests
{
    private static readonly BpeTokenizer Tokenizer = NewTokenizer();

    [Fact]
    public void EncodeLine_PutsTheTagsAsSingleTokens_BetweenThePieces()
    {
        List<int> tokens = AgentTokenization.EncodeLine(
            Tokenizer, "<intent=pomodoro_start;min=25><call>start_pomodoro(25)<result>ok> Il");

        int call = Tokenizer.FindToken("<call>");
        int result = Tokenizer.FindToken("<result>");

        Assert.Equal(BpeTokenizer.BosToken, tokens[0]);
        Assert.Single(tokens, token => token == call);
        Assert.Single(tokens, token => token == result);
        Assert.True(tokens.IndexOf(call) < tokens.IndexOf(result));
        // Redécodée, la suite de tokens redonne la ligne.
        Assert.Equal("<intent=pomodoro_start;min=25><call>start_pomodoro(25)<result>ok> Il", Tokenizer.Decode(tokens));
    }

    [Fact]
    public void Check_ReportsALineCutDifferently()
    {
        const string line = "<intent=meteo;meteo=pluie;temp_ext=9> Il";
        string good = string.Join(' ', AgentTokenization.EncodeLine(Tokenizer, line));

        AgentTokenization.Report report = AgentTokenization.Check(Tokenizer,
        [
            good + "\t" + line,
            "1 2 3\t" + line,          // des numéros qui ne correspondent pas
            "ligne sans tabulation",   // ignorée
        ]);

        Assert.Equal(2, report.Lines);
        Assert.Single(report.Differences);
    }
}
