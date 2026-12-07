using LlmLab.DatasetGenerator;
using LlmLab.DatasetGenerator.Agent;
using LlmLab.Evaluation;
using static LlmLab.Tests.Agent.AgentTestKit;

namespace LlmLab.Tests.Agent;

public class AgentLogCheckerTests
{
    private const string Nbsp = " ";

    private static readonly ResponseJudge Judge = new(
        AgentRecipes.Intents,
        new PhraseIndex(AgentRecipes.Intents, PhraseBook.Load(Path.Combine(AppContext.BaseDirectory, "Templates"))));

    // Deux vraies phrases de la section [pluie] de sortie.txt.
    private const string RainPhrase = "N'oublie pas ton parapluie, il pleut.";
    private const string OtherRainPhrase = "Il pleut et il fait <TEMP_EXT> : prends un parapluie !";

    private const string BoardLine =
        "AGENT|<intent=sortie>|<intent=sortie><call>get_weather()<result>meteo=pluie;temp_ext=9> " + RainPhrase + "|" + RainPhrase;

    [Fact]
    public void Check_SameToolsAndSamePhrase_Passes()
    {
        // Le PC rejoue l'échange : même appel, même phrase.
        var session = new ScriptedSession(Call("get_weather()"), Phrase(RainPhrase));

        AgentLogChecker.Report report = AgentLogChecker.Check(["I (12) boot: autre ligne", BoardLine + "\r"], session, Judge);

        Assert.True(report.Passed, string.Join(" / ", report.Problems));
        Assert.Equal((1, 1, 1, 0, 1), (report.Lines, report.SameTools, report.SamePhrase, report.DifferentButValid, report.SameFinalText));
        // Le faux outil du PC a rendu ce que la carte avait reçu.
        Assert.Equal(["meteo=pluie;temp_ext=9>"], session.Appended);
    }

    [Fact]
    public void Check_AnotherValidPhrase_IsAccepted()
    {
        // En int8, la carte et le PC peuvent choisir deux variantes : toléré si les deux sont valides.
        var session = new ScriptedSession(Call("get_weather()"), Phrase(OtherRainPhrase));

        AgentLogChecker.Report report = AgentLogChecker.Check([BoardLine], session, Judge);

        Assert.True(report.Passed, string.Join(" / ", report.Problems));
        Assert.Equal(0, report.SamePhrase);
        Assert.Equal(1, report.DifferentButValid);
    }

    [Fact]
    public void Check_DifferentTools_IsAProblem()
    {
        // Le PC répond sans appeler d'outil : la carte et lui n'ont pas fait le même choix.
        var session = new ScriptedSession(Phrase(RainPhrase));

        AgentLogChecker.Report report = AgentLogChecker.Check([BoardLine], session, Judge);

        Assert.False(report.Passed);
        Assert.Contains("outils différents", Assert.Single(report.Problems));
    }

    [Fact]
    public void Check_WrongFinalText_IsAProblem()
    {
        // La carte aurait mal remplacé le marqueur (« 9 degré » sans s, espace ordinaire).
        string line = "AGENT|<intent=sortie>|<intent=sortie><call>get_weather()<result>meteo=pluie;temp_ext=9> "
            + OtherRainPhrase + "|Il pleut et il fait 9 degré : prends un parapluie !";
        var session = new ScriptedSession(Call("get_weather()"), Phrase(OtherRainPhrase));

        AgentLogChecker.Report report = AgentLogChecker.Check([line], session, Judge);

        Assert.False(report.Passed);
        string problem = Assert.Single(report.Problems);
        Assert.Contains("texte final différent", problem);
        Assert.Contains($"9{Nbsp}degrés", problem);   // ce que le C# attendait
    }

    [Fact]
    public void Check_ExchangeTheBoardDidNotFinish_IsAProblem()
    {
        // La carte s'est arrêtée après l'appel : pas de phrase dans l'échange.
        string line = "AGENT|<intent=sortie>|<intent=sortie><call>get_weather()<result>meteo=pluie;temp_ext=9>|REFUS";

        AgentLogChecker.Report report = AgentLogChecker.Check([line], new ScriptedSession(), Judge);

        Assert.False(report.Passed);
        Assert.Contains("n'a pas terminé", Assert.Single(report.Problems));
    }

    [Fact]
    public void Check_WithoutAnyAgentLine_DoesNotPass()
    {
        Assert.False(AgentLogChecker.Check(["FIN"], new ScriptedSession(), Judge).Passed);
    }
}
