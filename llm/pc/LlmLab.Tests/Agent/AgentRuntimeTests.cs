using LlmLab.Agent;
using LlmLab.DatasetGenerator.Agent;
using static LlmLab.Tests.Agent.AgentTestKit;

namespace LlmLab.Tests.Agent;

public class AgentRuntimeTests
{
    private const string Nbsp = " ";

    [Fact]
    public void Run_WithoutToolCall_ReturnsThePhraseWithItsValues()
    {
        // L'information est déjà dans la demande : le modèle répond directement.
        var session = new ScriptedSession(Phrase("Il pleut, avec <TEMP_EXT>."));
        var weather = new FakeTool("get_weather", "meteo=soleil;temp_ext=30");
        var runtime = new AgentRuntime(session, [weather]);

        AgentAnswer answer = runtime.Run("<intent=meteo;meteo=pluie;temp_ext=9>");

        Assert.True(answer.Success, answer.Problem);
        Assert.Equal($"Il pleut, avec 9{Nbsp}degrés.", answer.Text);
        Assert.Empty(answer.Turns);
        Assert.Empty(weather.Calls);          // l'outil n'a PAS été appelé
        Assert.Empty(session.Appended);
    }

    [Fact]
    public void Run_WithOneToolCall_ExecutesTheToolAndFeedsTheResultBack()
    {
        var session = new ScriptedSession(Call("get_weather()"), Phrase("Il pleut et il fait <TEMP_EXT> : prends ton parapluie !"));
        var weather = new FakeTool("get_weather", "meteo=pluie;temp_ext=9");
        var runtime = new AgentRuntime(session, [weather]);

        AgentAnswer answer = runtime.Run("<intent=sortie>");

        Assert.True(answer.Success, answer.Problem);
        Assert.Equal($"Il pleut et il fait 9{Nbsp}degrés : prends ton parapluie !", answer.Text);
        Assert.Equal("<intent=sortie>", session.Request);
        Assert.Equal([""], weather.Calls);                              // un appel, sans argument
        Assert.Equal(["meteo=pluie;temp_ext=9>"], session.Appended);    // le résultat, balise fermée
        Assert.Equal([new ToolTurn(new ToolCall("get_weather", ""), "meteo=pluie;temp_ext=9")], answer.Turns);
    }

    [Fact]
    public void Run_WithTwoToolCalls_CombinesBothResults()
    {
        var session = new ScriptedSession(
            Call("get_weather()"),
            Call("read_environment()"),
            Phrase("Il fait <TEMP> ici et <TEMP_EXT> dehors : ouvre, ça va rafraîchir."));
        var runtime = new AgentRuntime(session,
        [
            new FakeTool("get_weather", "meteo=soleil;temp_ext=18"),
            new FakeTool("read_environment", "temp=29;hum=40;cov=bas"),
        ]);

        AgentAnswer answer = runtime.Run("<intent=aerer>");

        Assert.True(answer.Success, answer.Problem);
        Assert.Equal($"Il fait 29{Nbsp}degrés ici et 18{Nbsp}degrés dehors : ouvre, ça va rafraîchir.", answer.Text);
        Assert.Equal(["get_weather", "read_environment"], answer.Turns.Select(turn => turn.Call.Name));
        Assert.Equal(["meteo=soleil;temp_ext=18>", "temp=29;hum=40;cov=bas>"], session.Appended);
    }

    [Fact]
    public void Run_PassesTheArgumentToTheTool_AndUsesRequestFieldsForMarkers()
    {
        var session = new ScriptedSession(Call("start_pomodoro(25)"), Phrase("Pomodoro lancé : <MIN>."));
        var pomodoro = new FakeTool("start_pomodoro", "ok");
        var runtime = new AgentRuntime(session, [pomodoro]);

        AgentAnswer answer = runtime.Run("<intent=pomodoro_start;min=25>");

        Assert.True(answer.Success, answer.Problem);
        Assert.Equal(["25"], pomodoro.Calls);
        Assert.Equal(["ok>"], session.Appended);
        // <MIN> vient de la demande, pas de l'outil (qui n'a rendu que « ok »).
        Assert.Equal($"Pomodoro lancé : 25{Nbsp}minutes.", answer.Text);
    }

    // ---- Les garde-fous ------------------------------------------------------------------

    [Fact]
    public void Run_UnknownTool_Fails()
    {
        var runtime = new AgentRuntime(new ScriptedSession(Call("get_wether()")), [new FakeTool("get_weather", "ok")]);

        AgentAnswer answer = runtime.Run("<intent=meteo>");

        Assert.False(answer.Success);
        Assert.Contains("outil inconnu", answer.Problem);
    }

    [Theory]
    [InlineData("get_weather(")]        // parenthèse jamais fermée
    [InlineData("()")]                  // pas de nom
    [InlineData("bonjour")]
    public void Run_MalformedCall_Fails(string call)
    {
        var runtime = new AgentRuntime(new ScriptedSession(Call(call)), [new FakeTool("get_weather", "ok")]);

        AgentAnswer answer = runtime.Run("<intent=meteo>");

        Assert.False(answer.Success);
        Assert.Contains("mal écrit", answer.Problem);
    }

    [Fact]
    public void Run_ModelThatKeepsCallingTools_IsStoppedByTheLimit()
    {
        // Un modèle qui boucle : il rappelle le même outil sans jamais répondre.
        var session = new ScriptedSession([.. Enumerable.Repeat(Call("get_weather()"), 10)]);
        var weather = new FakeTool("get_weather", "meteo=pluie;temp_ext=9");
        var runtime = new AgentRuntime(session, [weather], maxCalls: 3);

        AgentAnswer answer = runtime.Run("<intent=meteo>");

        Assert.False(answer.Success);
        Assert.Contains("plus de 3 appels", answer.Problem);
        Assert.Equal(3, weather.Calls.Count);   // le quatrième n'a pas été exécuté
    }

    [Theory]
    [InlineData(StopReason.MaxTokens, "coupée")]
    [InlineData(StopReason.ContextFull, "plein")]
    public void Run_GenerationCutShort_Fails(StopReason reason, string expectedProblem)
    {
        var session = new ScriptedSession(new Generation(" Il pleut et", reason, 96));
        var runtime = new AgentRuntime(session, []);

        AgentAnswer answer = runtime.Run("<intent=meteo;meteo=pluie;temp_ext=9>");

        Assert.False(answer.Success);
        Assert.Contains(expectedProblem, answer.Problem);
    }

    [Theory]
    [InlineData("il fait beau")]            // texte libre
    [InlineData("meteo=pluie;temp_ext")]    // champ sans valeur
    [InlineData("")]
    public void Run_ToolReturningAMalformedResult_FailsBeforeWritingIt(string result)
    {
        var session = new ScriptedSession(Call("get_weather()"), Phrase("Il pleut."));
        var runtime = new AgentRuntime(session, [new FakeTool("get_weather", result)]);

        AgentAnswer answer = runtime.Run("<intent=meteo>");

        Assert.False(answer.Success);
        Assert.Contains("mal formé", answer.Problem);
        Assert.Empty(session.Appended);   // rien n'a été écrit dans le contexte du modèle
    }

    [Theory]
    [InlineData("Il fait 9 degrés.", "chiffre")]             // chiffre inventé
    [InlineData("Il y a <HUM> d'humidité.", "manque")]       // marqueur dont aucun outil n'a rendu la valeur
    public void Run_UntrustworthyPhrase_IsRefused(string phrase, string expectedProblem)
    {
        var session = new ScriptedSession(Call("get_weather()"), Phrase(phrase));
        var runtime = new AgentRuntime(session, [new FakeTool("get_weather", "meteo=pluie;temp_ext=9")]);

        AgentAnswer answer = runtime.Run("<intent=meteo>");

        Assert.False(answer.Success);
        Assert.Contains(expectedProblem, answer.Problem);
        Assert.Equal(phrase, answer.Phrase);   // la phrase brute reste disponible pour le diagnostic
    }

    [Fact]
    public void Run_MalformedRequest_FailsWithoutCallingTheModel()
    {
        var session = new ScriptedSession();
        var runtime = new AgentRuntime(session, []);

        Assert.False(runtime.Run("intent=meteo").Success);
        Assert.Empty(session.Request);
    }
}
