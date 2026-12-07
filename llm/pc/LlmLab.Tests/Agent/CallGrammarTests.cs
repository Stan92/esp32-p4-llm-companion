using LlmLab.Agent;
using LlmLab.DatasetGenerator.Agent;
using LlmLab.Inference;
using LlmLab.Tokenizer;
using static LlmLab.Tests.Agent.AgentTestKit;

namespace LlmLab.Tests.Agent;

public class CallGrammarTests
{
    private static readonly BpeTokenizer Tokenizer = NewTokenizer();

    private static CallGrammar NewGrammar(bool exactArguments = false, string request = "<intent=pomodoro_start;min=25>")
    {
        var grammar = new CallGrammar(Tokenizer, ToolCatalog.All, exactArguments);
        grammar.Reset(request);
        return grammar;
    }

    /// <summary>Fait « écrire » des tokens au modèle, désignés par leur texte.</summary>
    private static void Accept(CallGrammar grammar, params string[] tokens)
    {
        foreach (string token in tokens)
        {
            grammar.Accept(Tokenizer.FindToken(token));
        }
    }

    /// <summary>Applique la grammaire à des logits tous égaux et rend le texte des tokens encore permis.</summary>
    private static HashSet<string> Allowed(CallGrammar grammar)
    {
        var logits = new float[Tokenizer.VocabSize];
        grammar.Apply(logits);
        return [.. Enumerable.Range(0, logits.Length)
            .Where(id => !float.IsNegativeInfinity(logits[id]))
            .Select(Tokenizer.GetTokenText)];
    }

    // ---- La règle, sur du texte ----------------------------------------------------------

    [Theory]
    [InlineData("")]                      // rien encore : tout début est possible
    [InlineData("g")]
    [InlineData("get_weather")]
    [InlineData("get_weather(")]
    [InlineData("get_weather()")]
    [InlineData("start_pomodoro(")]
    [InlineData("start_pomodoro(2")]
    [InlineData("start_pomodoro(180")]
    [InlineData("start_pomodoro(25)")]
    [InlineData("start_pomodoro(5)")]
    public void IsCallPrefix_AcceptsTheBeginningOfAValidCall(string text)
    {
        Assert.True(NewGrammar().IsCallPrefix(text));
    }

    [Theory]
    [InlineData("get_wether")]            // faute dans le nom
    [InlineData("Get_weather")]
    [InlineData("get_weather(5")]         // cet outil n'a pas d'argument
    [InlineData("get_weather())")]
    [InlineData("start_pomodoro()")]         // celui-ci en exige un
    [InlineData("start_pomodoro(abc")]
    [InlineData("start_pomodoro(1800")]      // quatre chiffres
    [InlineData("start_pomodoro(25))")]
    [InlineData("start_pomodoro(25)x")]
    [InlineData(" get_weather")]
    public void IsCallPrefix_RejectsEverythingElse(string text)
    {
        Assert.False(NewGrammar().IsCallPrefix(text));
    }

    [Theory]
    [InlineData("get_weather()", true)]
    [InlineData("start_pomodoro(25)", true)]
    [InlineData("get_weather(", false)]
    [InlineData("start_pomodoro(25", false)]
    public void IsCompleteCall_IsTrueOnlyOnceTheParenthesisIsClosed(string text, bool expected)
    {
        Assert.Equal(expected, NewGrammar().IsCompleteCall(text));
    }

    [Fact]
    public void ExactArguments_OnlyAcceptTheValueOfTheRequest()
    {
        CallGrammar grammar = NewGrammar(exactArguments: true, request: "<intent=pomodoro_start;min=25>");

        Assert.True(grammar.IsCallPrefix("start_pomodoro(2"));
        Assert.True(grammar.IsCallPrefix("start_pomodoro(25)"));
        Assert.False(grammar.IsCallPrefix("start_pomodoro(3"));     // 3 ne commence pas « 25 »
        Assert.False(grammar.IsCallPrefix("start_pomodoro(2)"));    // 2 n'est pas 25
        Assert.False(grammar.IsCallPrefix("start_pomodoro(250"));
        // Les outils sans argument ne sont pas concernés.
        Assert.True(grammar.IsCallPrefix("get_weather()"));
    }

    [Fact]
    public void ExactArguments_WithoutTheValueInTheRequest_ForbidTheTool()
    {
        CallGrammar grammar = NewGrammar(exactArguments: true, request: "<intent=meteo>");

        Assert.True(grammar.IsCallPrefix("start_pomodoro("));     // le nom reste écrivable…
        Assert.False(grammar.IsCallPrefix("start_pomodoro(2"));   // …mais aucun chiffre ne passe
    }

    // ---- Le masque, sur des tokens -------------------------------------------------------

    [Fact]
    public void Apply_OutsideACall_OnlyForbidsTheResultTag()
    {
        HashSet<string> allowed = Allowed(NewGrammar());

        Assert.DoesNotContain("<result>", allowed);
        Assert.Equal(Tokenizer.VocabSize - 1, allowed.Count);
    }

    [Fact]
    public void Apply_RightAfterTheCallTag_KeepsOnlyBeginningsOfToolNames()
    {
        CallGrammar grammar = NewGrammar();
        Accept(grammar, "<call>");

        HashSet<string> allowed = Allowed(grammar);

        // Des lettres seules et des morceaux de plusieurs lettres, pourvu qu'un outil commence ainsi.
        Assert.Contains("g", allowed);        // get_weather, get_forecast, get_rain
        Assert.Contains("get", allowed);
        Assert.Contains("start", allowed);
        Assert.Contains("r", allowed);        // read_environment
        Assert.DoesNotContain("z", allowed);
        Assert.DoesNotContain("25", allowed);
        Assert.DoesNotContain("(", allowed);
        Assert.DoesNotContain(" ", allowed);
        Assert.DoesNotContain("<s>", allowed);       // pas de fin de texte au milieu d'un appel
        Assert.DoesNotContain("<call>", allowed);
        Assert.DoesNotContain("<result>", allowed);
    }

    [Fact]
    public void Apply_InsideTheParentheses_KeepsDigitsThenTheClosingParenthesis()
    {
        CallGrammar grammar = NewGrammar();
        Accept(grammar, "<call>", "start", "_pomodoro", "(");

        HashSet<string> afterOpening = Allowed(grammar);
        Assert.Contains("2", afterOpening);
        Assert.Contains("25", afterOpening);            // un token de deux chiffres passe aussi
        Assert.DoesNotContain(")", afterOpening);       // pas de parenthèse fermée sur rien
        Assert.DoesNotContain("a", afterOpening);

        Accept(grammar, "25");
        HashSet<string> afterDigits = Allowed(grammar);
        Assert.Contains(")", afterDigits);
        Assert.Contains("0", afterDigits);              // un troisième chiffre reste possible
        Assert.DoesNotContain("25", afterDigits);       // mais pas deux de plus
    }

    [Fact]
    public void Apply_OnceTheCallIsComplete_ForcesTheResultTag()
    {
        CallGrammar grammar = NewGrammar();
        Accept(grammar, "<call>", "get", "_we", "ather", "()");

        Assert.Equal(["<result>"], Allowed(grammar));
    }

    [Fact]
    public void Accept_TheResultTag_ReturnsToFreeText()
    {
        CallGrammar grammar = NewGrammar();
        Accept(grammar, "<call>", "get", "_we", "ather", "()", "<result>");

        Assert.Contains("z", Allowed(grammar));
    }

    // ---- De bout en bout : faux modèle, vraie session, vrai orchestrateur ----------------

    /// <summary>
    /// Un faux modèle têtu : après la demande il ouvre un appel, puis il veut écrire « z » à
    /// chaque token. Après le résultat de l'outil, il écrit « Il » et s'arrête.
    /// </summary>
    private static FakeTransformer StubbornModel()
    {
        int closing = Tokenizer.FindToken(">");
        int seenClosings = 0;
        return new FakeTransformer(Tokenizer.VocabSize, seqLen: 128, (token, _) =>
        {
            if (token == closing)
            {
                // Premier « > » : la fin de la demande. Second : la fin du résultat de l'outil.
                seenClosings++;
                return seenClosings == 1 ? Tokenizer.FindToken("<call>") : Tokenizer.FindToken(" Il");
            }

            return token == Tokenizer.FindToken(" Il") ? BpeTokenizer.BosToken : Tokenizer.FindToken("z");
        });
    }

    [Fact]
    public void WithTheGrammar_AStubbornModelStillWritesAValidCall()
    {
        FakeTransformer model = StubbornModel();
        var grammar = new CallGrammar(Tokenizer, ToolCatalog.All);
        var session = new ModelSession(model, Tokenizer, new Sampler(Tokenizer.VocabSize, temperature: 0f), grammar);
        var tool = new FakeTool("get_forecast", "pomodoros=4");
        var runtime = new AgentRuntime(session, [tool], maxTokensPerStep: 40);

        AgentAnswer answer = runtime.Run("<intent=prevision>");

        // Le modèle voulait « zzzz… » : la grammaire l'a obligé à écrire un nom d'outil existant.
        // (Lequel ? Celui que ses scores préfèrent parmi les débuts permis : ici get_forecast.)
        Assert.True(answer.Success, answer.Problem);
        Assert.Equal("Il", answer.Text);
        Assert.Equal([new ToolTurn(new ToolCall("get_forecast", ""), "pomodoros=4")], answer.Turns);
        Assert.Single(tool.Calls);
    }

    [Fact]
    public void WithoutTheGrammar_TheSameModelWritesGarbage()
    {
        var session = new ModelSession(StubbornModel(), Tokenizer, new Sampler(Tokenizer.VocabSize, temperature: 0f));
        var tool = new FakeTool("stop_pomodoro", "pomodoros=4");
        var runtime = new AgentRuntime(session, [tool], maxTokensPerStep: 40);

        AgentAnswer answer = runtime.Run("<intent=pomodoro_stop;raison=abandon>");

        Assert.False(answer.Success);
        Assert.Empty(tool.Calls);   // aucun outil n'a pu être exécuté
    }
}

public class ModelSessionTests
{
    private static readonly BpeTokenizer Tokenizer = NewTokenizer();

    /// <summary>Un faux modèle qui écrit « abc », puis s'arrête.</summary>
    private static FakeTransformer AbcModel() => new(Tokenizer.VocabSize, seqLen: 64, (token, _) =>
        token == Tokenizer.FindToken(">") ? Tokenizer.FindToken("a")
        : token == Tokenizer.FindToken("a") ? Tokenizer.FindToken("b")
        : token == Tokenizer.FindToken("b") ? Tokenizer.FindToken("c")
        : BpeTokenizer.BosToken);

    [Fact]
    public void Generate_GivesTheSameTokensAsTheGeneratorOfModule1()
    {
        // La session est une autre façon d'écrire la boucle du module 1 : sur une demande
        // simple, elle doit produire exactement les mêmes tokens.
        const string request = "<intent=meteo>";
        var sampler = new Sampler(Tokenizer.VocabSize, temperature: 0f);
        IReadOnlyList<int> prompt = Tokenizer.Encode(request, addBos: true, addEos: false);
        List<int> expected = [prompt[0], .. new TokenGenerator(AbcModel(), sampler).Generate(prompt)];

        var session = new ModelSession(AbcModel(), Tokenizer, sampler);
        session.Start(request);
        Generation generation = session.Generate(maxTokens: 20);

        Assert.Equal(expected, session.Tokens);
        Assert.Equal("abc", generation.Text);
        Assert.Equal(StopReason.EndOfText, generation.Reason);
        Assert.Equal(3, generation.Tokens);
    }

    [Fact]
    public void EachTokenIsReadExactlyOnce_EvenAcrossSeveralTurns()
    {
        // C'est LA propriété qui rend l'agent abordable sur la carte : quand le résultat d'un
        // outil arrive, le début de l'échange n'est pas recalculé.
        FakeTransformer model = new(Tokenizer.VocabSize, seqLen: 64, (token, _) =>
            token == Tokenizer.FindToken("<call>") ? Tokenizer.FindToken("<result>")
            : token == Tokenizer.FindToken(">") ? Tokenizer.FindToken("<call>")
            : BpeTokenizer.BosToken);
        var session = new ModelSession(model, Tokenizer, new Sampler(Tokenizer.VocabSize, temperature: 0f));

        session.Start("<intent=meteo>");
        Generation first = session.Generate(20);        // écrit <call> puis <result>
        session.Append("ok");                           // le code écrit un résultat (sans « > » : le modèle s'arrêtera)
        Generation second = session.Generate(20);

        Assert.Equal(StopReason.ResultTag, first.Reason);
        Assert.Equal("<call>", first.Text);             // la balise <result> n'est pas dans le texte
        Assert.Equal(StopReason.EndOfText, second.Reason);

        // Positions 0, 1, 2… sans trou ni répétition, et dans l'ordre des tokens du contexte.
        Assert.Equal(Enumerable.Range(0, session.Tokens.Count), model.Calls.Select(call => call.Position));
        Assert.Equal(session.Tokens, model.Calls.Select(call => call.Token));
        Assert.Equal(session.Tokens.Count, session.ModelCalls);
    }

    [Fact]
    public void Append_DoesNotAddTheDummySpace()
    {
        var session = new ModelSession(AbcModel(), Tokenizer, new Sampler(Tokenizer.VocabSize, temperature: 0f));
        session.Start("<intent=meteo>");
        int before = session.Tokens.Count;

        session.Append("25");

        // « 25 » est un token du vocabulaire de test (fusion de « 2 » et « 5 ») : un seul token
        // ajouté. Avec l'espace factice, il y en aurait deux.
        Assert.Equal(before + 1, session.Tokens.Count);
        Assert.Equal(Tokenizer.FindToken("25"), session.Tokens[^1]);
    }

    [Fact]
    public void Generate_StopsAtTheTokenLimit()
    {
        // Ce modèle n'écrit jamais le token de fin.
        FakeTransformer model = new(Tokenizer.VocabSize, seqLen: 64, (_, _) => Tokenizer.FindToken("z"));
        var session = new ModelSession(model, Tokenizer, new Sampler(Tokenizer.VocabSize, temperature: 0f));
        session.Start("<intent=meteo>");

        Generation generation = session.Generate(maxTokens: 5);

        Assert.Equal(StopReason.MaxTokens, generation.Reason);
        Assert.Equal("zzzzz", generation.Text);
    }

    [Fact]
    public void Generate_StopsWhenTheContextIsFull()
    {
        FakeTransformer model = new(Tokenizer.VocabSize, seqLen: 20, (_, _) => Tokenizer.FindToken("z"));
        var session = new ModelSession(model, Tokenizer, new Sampler(Tokenizer.VocabSize, temperature: 0f));
        session.Start("<intent=meteo>");

        Generation generation = session.Generate(maxTokens: 100);

        Assert.Equal(StopReason.ContextFull, generation.Reason);
        Assert.True(model.Calls.All(call => call.Position < 20));
    }

    [Fact]
    public void Constructor_RefusesATokenizerWithoutTheTags()
    {
        // Le tokenizer du module 1 (TinyStories) ne connaît pas <result>.
        BpeTokenizer old = BpeTokenizer.Load(TestPaths.Tok512, 512);
        var model = new FakeTransformer(512, 64, (_, _) => 1);

        Assert.Throws<ArgumentException>(() => new ModelSession(model, old, new Sampler(512, temperature: 0f)));
    }
}
