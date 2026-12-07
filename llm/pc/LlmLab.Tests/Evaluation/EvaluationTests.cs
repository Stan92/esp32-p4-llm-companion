using LlmLab.DatasetGenerator;
using LlmLab.DatasetGenerator.Intents;
using LlmLab.Evaluation;

namespace LlmLab.Tests.Evaluation;

public class PhraseIndexTests
{
    private static PhraseIndex NewIndex()
    {
        var book = new PhraseBook();
        book.AddFile("confort",
        [
            "[chaud]", "Il fait chaud : <TEMP>.", "{Pas terrible|Bof} : il fait <TEMP>.",
            "[froid]", "Il fait frais : <TEMP>.", "{Pas terrible|Bof} : il fait <TEMP>.",
            "[sec]", "Air sec.", "[humide]", "Air humide.", "[confortable]", "On est bien.",
        ]);
        return new PhraseIndex([new ConfortIntent()], book);
    }

    [Fact]
    public void SituationsOf_KnownPhrase_ReturnsItsSituation()
    {
        Assert.Equal(["chaud"], NewIndex().SituationsOf("confort", "Il fait chaud : <TEMP>."));
    }

    [Fact]
    public void SituationsOf_ExpandsVariants_AndKeepsEverySituationOfASharedPhrase()
    {
        IReadOnlySet<string>? situations = NewIndex().SituationsOf("confort", "Bof : il fait <TEMP>.");

        Assert.NotNull(situations);
        Assert.Equal(["chaud", "froid"], situations.Order(StringComparer.Ordinal));
    }

    [Fact]
    public void SituationsOf_UnknownPhraseOrIntent_ReturnsNull()
    {
        Assert.Null(NewIndex().SituationsOf("confort", "Il fait beau."));
        Assert.Null(NewIndex().SituationsOf("meteo", "Il fait chaud : <TEMP>."));
    }

    [Fact]
    public void Count_IsTheNumberOfDistinctPhrasesPerIntent()
    {
        // 2 + 2 phrases propres, 2 partagées, 3 phrases seules.
        Assert.Equal(7, NewIndex().Count);
    }
}

public class ResponseJudgeTests
{
    /// <summary>Un juge construit sur les VRAIS gabarits.</summary>
    private static readonly ResponseJudge Judge = NewJudge();

    private static ResponseJudge NewJudge()
    {
        PhraseBook phrases = PhraseBook.Load(Path.Combine(AppContext.BaseDirectory, "Templates"));
        return new ResponseJudge(IntentCatalog.All, new PhraseIndex(IntentCatalog.All, phrases));
    }

    [Fact]
    public void Judge_RightPhrase_IsValid()
    {
        Judgment judgment = Judge.Judge("<intent=sortie;meteo=soleil;temp_ext=37>", "Il fait <TEMP_EXT> : pense à boire !", finished: true);

        Assert.Equal(Verdict.Valid, judgment.Verdict);
        Assert.Equal("sortie", judgment.Intent);
        Assert.Equal("chaud", judgment.ExpectedSituation);
    }

    [Fact]
    public void Judge_PhraseOfAnotherSituation_IsWrongSituation()
    {
        Judgment judgment = Judge.Judge(
            "<intent=sortie;meteo=soleil;temp_ext=37>", "Il fait <TEMP_EXT>, tu peux sortir tranquille.", finished: true);

        Assert.Equal(Verdict.WrongSituation, judgment.Verdict);
        Assert.Contains("[doux]", judgment.Detail);
    }

    [Fact]
    public void Judge_InventedPhrase_IsUnknownPhrase()
    {
        Judgment judgment = Judge.Judge("<intent=sortie;meteo=soleil;temp_ext=37>", "Il fait très beau dehors.", finished: true);

        Assert.Equal(Verdict.UnknownPhrase, judgment.Verdict);
    }

    [Theory]
    [InlineData("Il fait 37 degrés : pense à boire !", true)]   // chiffre inventé
    [InlineData("Il fait <TEMP> : pense à boire !", true)]      // marqueur d'un champ absent de l'entrée
    [InlineData("", true)]                                       // rien
    [InlineData("Il fait <TEMP_EXT> : pense à boire !", false)] // bonne phrase, mais le modèle ne s'arrête pas
    public void Judge_BrokenForm_IsInvalidFormat(string output, bool finished)
    {
        Judgment judgment = Judge.Judge("<intent=sortie;meteo=soleil;temp_ext=37>", output, finished);

        Assert.Equal(Verdict.InvalidFormat, judgment.Verdict);
        Assert.NotEmpty(judgment.Detail);
    }

    [Fact]
    public void Judge_PhraseSharedByTwoSituations_IsValidForBoth()
    {
        const string shared = "Pas très confortable : il fait <TEMP>.";

        Assert.Equal(Verdict.Valid, Judge.Judge("<intent=confort;temp=30;hum=50>", shared, true).Verdict);
        Assert.Equal(Verdict.Valid, Judge.Judge("<intent=confort;temp=10;hum=50>", shared, true).Verdict);
        Assert.Equal(Verdict.WrongSituation, Judge.Judge("<intent=confort;temp=22;hum=50>", shared, true).Verdict);
    }

    [Theory]
    [InlineData("<intent=danse;pas=3>")]
    [InlineData("intent=sortie")]
    public void Judge_UnknownIntentOrMalformedInput_Throws(string input)
    {
        Assert.Throws<FormatException>(() => Judge.Judge(input, "Bonjour.", finished: true));
    }

    [Fact]
    public void Judge_EveryGeneratedExample_IsValid()
    {
        // Le juge et le générateur doivent être d'accord : toute ligne du jeu de données est « valide ».
        var builder = new DatasetBuilder(IntentCatalog.All, PhraseBook.Load(Path.Combine(AppContext.BaseDirectory, "Templates")));
        foreach (Example example in builder.Generate(20_000, seed: 9))
        {
            Judgment judgment = Judge.Judge(example.Input, example.Output, finished: true);
            Assert.True(judgment.Verdict == Verdict.Valid, $"{example.ToLine()} : {judgment.Detail}");
            Assert.Equal(example.Situation, judgment.ExpectedSituation);
        }
    }
}

public class EvaluatorTests
{
    /// <summary>Faux générateur : renvoie des réponses écrites d'avance (pas de modèle à charger).</summary>
    private sealed class ScriptedGenerator(Dictionary<string, GeneratedResponse> answers) : IResponseGenerator
    {
        public int Calls { get; private set; }

        public GeneratedResponse Generate(string input)
        {
            Calls++;
            return answers[input];
        }
    }

    private static ResponseJudge NewJudge()
    {
        PhraseBook phrases = PhraseBook.Load(Path.Combine(AppContext.BaseDirectory, "Templates"));
        return new ResponseJudge(IntentCatalog.All, new PhraseIndex(IntentCatalog.All, phrases));
    }

    [Fact]
    public void Run_CountsVerdictsAndGroupsByIntentAndSituation()
    {
        var generator = new ScriptedGenerator(new()
        {
            ["<intent=meteo;meteo=soleil;temp_ext=20>"] = new("Il fait beau, <TEMP_EXT> dehors.", true, 8),
            ["<intent=meteo;meteo=pluie;temp_ext=9>"] = new("Il fait beau, <TEMP_EXT> dehors.", true, 8),   // phrase de [soleil]
            ["<intent=pomodoro_start;min=25;pomodoros=0>"] = new("C'est parti pour <MIN> de concentration !", true, 6),
            ["<intent=pomodoro_start;min=25;pomodoros=2>"] = new("Encore 25 minutes.", true, 7),              // chiffre
        });

        EvaluationReport report = Evaluator.Run(
            ["<intent=meteo;meteo=soleil;temp_ext=20>", "<intent=meteo;meteo=pluie;temp_ext=9>",
             "<intent=pomodoro_start;min=25;pomodoros=0>", "<intent=pomodoro_start;min=25;pomodoros=2>"],
            generator, NewJudge());

        Assert.Equal(4, report.Total);
        Assert.Equal(2, report.Count(Verdict.Valid));
        Assert.Equal(1, report.Count(Verdict.WrongSituation));
        Assert.Equal(1, report.Count(Verdict.InvalidFormat));
        Assert.Equal(0.5, report.ValidShare);
        Assert.Equal(29, report.GeneratedTokens);
        Assert.Equal(["meteo", "pomodoro_start"], report.ByIntent().Select(group => group.Key));
        Assert.Equal(
            [("meteo", "pluie"), ("meteo", "soleil"), ("pomodoro_start", "premier"), ("pomodoro_start", "suite")],
            report.BySituation().Select(group => group.Key));
    }

    [Fact]
    public void Run_Repetitions_AsksSeveralAnswersPerInput_AndReportsProgress()
    {
        var generator = new ScriptedGenerator(new() { ["<intent=meteo;meteo=soleil;temp_ext=20>"] = new("Il fait beau, <TEMP_EXT> dehors.", true, 8) });
        var progress = new List<int>();

        EvaluationReport report = Evaluator.Run(["<intent=meteo;meteo=soleil;temp_ext=20>"], generator, NewJudge(), repetitions: 3, progress.Add);

        Assert.Equal(3, generator.Calls);
        Assert.Equal(3, report.Total);
        Assert.Equal([1], progress);
    }

    [Fact]
    public void Run_EmptyReport_HasZeroValidShare()
    {
        var generator = new ScriptedGenerator([]);
        Assert.Equal(0, Evaluator.Run([], generator, NewJudge()).ValidShare);
    }

    [Fact]
    public void ReadDistinctInputs_KeepsFirstOccurrenceOrder_AndIgnoresThePhrase()
    {
        IReadOnlyList<string> inputs = Evaluator.ReadDistinctInputs(
        [
            "<intent=meteo;meteo=pluie;temp_ext=9> Il pleut, <TEMP_EXT>.",
            "<intent=pomodoro_stop;raison=abandon;pomodoros=0> Compris, j'arrête le Pomodoro.",
            "",
            "<intent=meteo;meteo=pluie;temp_ext=9> La pluie tombe, <TEMP_EXT>.",
        ]);

        Assert.Equal(["<intent=meteo;meteo=pluie;temp_ext=9>", "<intent=pomodoro_stop;raison=abandon;pomodoros=0>"], inputs);
    }

    [Fact]
    public void ReadDistinctInputs_LineWithoutInput_Throws()
    {
        Assert.Throws<FormatException>(() => Evaluator.ReadDistinctInputs(["Bonjour."]));
    }
}
