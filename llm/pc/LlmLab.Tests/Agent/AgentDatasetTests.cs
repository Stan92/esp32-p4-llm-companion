using LlmLab.DatasetGenerator;
using LlmLab.DatasetGenerator.Agent;
using LlmLab.DatasetGenerator.Intents;

namespace LlmLab.Tests.Agent;

public class AgentFormatTests
{
    [Fact]
    public void FormatLine_WithoutTool_IsTheLineOfModule2()
    {
        string line = AgentFormat.FormatLine("<intent=sortie;meteo=pluie;temp_ext=9>", [], "Il pleut.");

        Assert.Equal("<intent=sortie;meteo=pluie;temp_ext=9> Il pleut.", line);
    }

    [Fact]
    public void FormatLine_WithTools_PutsNoSpaceAroundTheTags()
    {
        string line = AgentFormat.FormatLine(
            "<intent=aerer>",
            [
                new ToolTurn(new ToolCall("get_weather", ""), "meteo=pluie;temp_ext=9"),
                new ToolTurn(new ToolCall("read_environment", ""), "temp=22;hum=45;cov=bas"),
            ],
            "Garde fermé.");

        Assert.Equal(
            "<intent=aerer><call>get_weather()<result>meteo=pluie;temp_ext=9>"
            + "<call>read_environment()<result>temp=22;hum=45;cov=bas> Garde fermé.",
            line);
    }

    [Fact]
    public void ParseLine_IsTheInverseOfFormatLine()
    {
        ToolTurn[] turns = [new(new ToolCall("start_pomodoro", "25"), "ok")];
        string line = AgentFormat.FormatLine("<intent=pomodoro_start;min=25>", turns, "Pomodoro lancé : <MIN>.");

        (string request, IReadOnlyList<ToolTurn> parsedTurns, string output) = AgentFormat.ParseLine(line);

        Assert.Equal("<intent=pomodoro_start;min=25>", request);
        Assert.Equal(turns, parsedTurns);
        Assert.Equal("Pomodoro lancé : <MIN>.", output);
    }

    [Theory]
    [InlineData("pas de demande")]
    [InlineData("<intent=meteo>")]                                   // pas de phrase
    [InlineData("<intent=meteo><call>get_weather() Il pleut.")]      // appel sans résultat
    [InlineData("<intent=meteo><call>get_weather<result>ok> Oui.")]  // appel sans parenthèses
    public void ParseLine_MalformedLine_Throws(string line)
    {
        Assert.Throws<FormatException>(() => AgentFormat.ParseLine(line));
    }

    [Theory]
    [InlineData("get_weather()", "get_weather", "")]
    [InlineData("start_pomodoro(25)", "start_pomodoro", "25")]
    public void ParseCall_SplitsNameAndArgument(string text, string name, string argument)
    {
        Assert.Equal(new ToolCall(name, argument), AgentFormat.ParseCall(text));
    }

    [Theory]
    [InlineData("get_weather")]
    [InlineData("get_weather(")]
    [InlineData("()")]
    public void ParseCall_NotACall_ReturnsNull(string text)
    {
        Assert.Null(AgentFormat.ParseCall(text));
    }

    [Fact]
    public void FormatResult_AndParseResult_AreInverse()
    {
        Field[] fields = [new("meteo", "pluie"), new("temp_ext", -3)];

        Assert.Equal("meteo=pluie;temp_ext=-3", AgentFormat.FormatResult(fields));
        Assert.Equal(fields, AgentFormat.ParseResult("meteo=pluie;temp_ext=-3"));
        Assert.Equal("ok", AgentFormat.FormatResult([]));
        Assert.Empty(AgentFormat.ParseResult("ok"));
    }
}

public class AererIntentTests
{
    [Theory]
    // Air chargé : il faut aérer, quoi qu'il arrive.
    [InlineData("soleil", 15, 22, "haut", "charge")]
    [InlineData("brouillard", 2, 22, "haut", "charge")]
    [InlineData("pluie", 15, 22, "haut", "charge_mauvais_temps")]
    [InlineData("orage", 25, 30, "haut", "charge_mauvais_temps")]
    // Air correct et mauvais temps : on garde fermé, même s'il fait chaud dedans.
    [InlineData("pluie", 15, 30, "bas", "mauvais_temps")]
    [InlineData("neige", -5, 20, "moyen", "mauvais_temps")]
    // Air correct, temps sec : on n'ouvre que pour rafraîchir. Les deux seuils, au degré près.
    [InlineData("soleil", 22, 27, "bas", "rafraichir")]
    [InlineData("nuages", 22, 26, "bas", "inutile")]     // pas assez chaud dedans
    [InlineData("soleil", 23, 27, "bas", "chaud_dehors")]   // pas assez frais dehors
    [InlineData("soleil", 35, 35, "moyen", "chaud_dehors")]
    [InlineData("nuit", 30, 38, "bas", "chaud_dehors")]     // un peu moins chaud dehors, mais pas frais
    [InlineData("nuages", 5, 20, "bas", "inutile")]
    public void Classify_FollowsThePriorityOrder(string meteo, int tempExt, int temp, string cov, string expected)
    {
        Assert.Equal(expected, AererIntent.Classify(meteo, tempExt, temp, cov));
    }

    [Fact]
    public void Draw_ReachesEverySituation()
    {
        var intent = new AererIntent();
        var random = new Random(1);
        HashSet<string> seen = [.. Enumerable.Range(0, 5_000).Select(_ => intent.Draw(random).Situation)];

        Assert.Equal(intent.Situations.Order(), seen.Order());
    }

    [Fact]
    public void Draw_ShowsAHotRoomWithHotAirOutside_AboutAsOftenAsAHotRoomWorthOpening()
    {
        // Pièce chaude : 27 degrés ou plus. Frais dehors : 22 degrés ou moins.
        // Les deux moitiés du seuil extérieur doivent peser autant l'une que l'autre : si
        // « trop chaud dehors » est rare, le modèle apprend à ouvrir dès que la pièce est chaude.
        var intent = new AererIntent();
        var random = new Random(1);
        int worthOpening = 0;
        int hotOutside = 0;

        for (int i = 0; i < 20_000; i++)
        {
            Scenario scenario = intent.Draw(random);
            bool dry = scenario.Fields.Text("meteo") is not ("pluie" or "neige" or "orage");
            if (!dry || scenario.Fields.Text("cov") == "haut" || scenario.Fields.Int("temp") < 27)
            {
                continue;
            }

            if (scenario.Fields.Int("temp_ext") <= 22)
            {
                Assert.Equal("rafraichir", scenario.Situation);
                worthOpening++;
            }
            else
            {
                Assert.Equal("chaud_dehors", scenario.Situation);
                hotOutside++;
            }
        }

        Assert.InRange((double)hotOutside / worthOpening, 0.8, 1.6);
    }

    [Fact]
    public void Draw_ShowsBothSidesOfTheOutsideThreshold_Often()
    {
        // Pièce chaude, temps sec, air correct : de 18 à 22 degrés dehors on ouvre, de 23 à 27
        // on garde fermé. Ces dix valeurs décident où le modèle place son seuil : chacune doit
        // revenir souvent, et les deux côtés peser à peu près autant.
        var intent = new AererIntent();
        var random = new Random(1);
        int justBelow = 0;
        int justAbove = 0;
        const int draws = 20_000;

        for (int i = 0; i < draws; i++)
        {
            Scenario scenario = intent.Draw(random);
            bool dry = scenario.Fields.Text("meteo") is not ("pluie" or "neige" or "orage");
            int outside = scenario.Fields.Int("temp_ext");
            if (!dry || scenario.Fields.Text("cov") == "haut" || scenario.Fields.Int("temp") < 27)
            {
                continue;
            }

            if (outside is >= 18 and <= 22)
            {
                Assert.Equal("rafraichir", scenario.Situation);
                justBelow++;
            }
            else if (outside is >= 23 and <= 27)
            {
                Assert.Equal("chaud_dehors", scenario.Situation);
                justAbove++;
            }
        }

        Assert.True(justBelow > draws * 3 / 100, $"seulement {justBelow} tirages juste sous le seuil");
        Assert.InRange((double)justAbove / justBelow, 0.7, 1.6);
    }

    [Fact]
    public void Draw_KeepsEveryValueInsideTheRangesTheBoardEnforces()
    {
        var intent = new AererIntent();
        var random = new Random(2);

        for (int i = 0; i < 20_000; i++)
        {
            Scenario scenario = intent.Draw(random);
            string meteo = scenario.Fields.Text("meteo");

            Assert.Contains(meteo, (string[])["soleil", "nuages", "pluie", "neige", "orage", "brouillard", "nuit"]);
            Assert.InRange(scenario.Fields.Int("temp_ext"), -20, 45);
            Assert.InRange(scenario.Fields.Int("temp"), 5, 40);
            Assert.InRange(scenario.Fields.Int("hum"), 10, 95);
            if (meteo == "nuit")
            {
                Assert.InRange(scenario.Fields.Int("temp_ext"), -20, 32);
            }
        }
    }
}

/// <summary>Tests sur les vraies phrases et les vraies recettes.</summary>
public class AgentDatasetTests
{
    private static readonly PhraseBook Phrases =
        PhraseBook.Load(Path.Combine(AppContext.BaseDirectory, "Templates"));

    private static readonly List<AgentExample> Sample =
        [.. new AgentDatasetBuilder(AgentRecipes.All, Phrases).Generate(20_000, seed: 3)];

    [Fact]
    public void Templates_PassTheChecker_IncludingTheNewIntent()
    {
        Assert.Empty(TemplateChecker.Check(AgentRecipes.Intents, Phrases));
    }

    [Fact]
    public void TheCorpusOfModule2_DoesNotContainTheNewIntent()
    {
        // aerer n'est pas dans IntentCatalog.All : le corpus du module 2 reste identique.
        Assert.DoesNotContain(IntentCatalog.All, intent => intent.Name == "aerer");
        Assert.DoesNotContain(IntentCatalog.All, intent => intent.Name is "prevision" or "parapluie" or "barometre" or "fenetre");

        // Cinq intentions n'existent qu'en mode agent : aerer, prevision, parapluie, barometre, fenetre.
        Assert.Equal(IntentCatalog.All.Count + 5, AgentRecipes.All.Count);
    }

    [Fact]
    public void Generate_SameSeed_GivesSameLines()
    {
        var builder = new AgentDatasetBuilder(AgentRecipes.All, Phrases);

        Assert.Equal(
            builder.Generate(500, seed: 9).Select(example => example.ToLine()),
            builder.Generate(500, seed: 9).Select(example => example.ToLine()));
    }

    [Fact]
    public void EveryLine_ParsesBackToItsParts()
    {
        foreach (AgentExample example in Sample)
        {
            (string request, IReadOnlyList<ToolTurn> turns, string output) = AgentFormat.ParseLine(example.ToLine());

            Assert.Equal(example.Request, request);
            Assert.Equal(example.Turns, turns);
            Assert.Equal(example.Canonical.Output, output);
        }
    }

    [Fact]
    public void TheThreeCasesArePresent_NoCall_OneCall_TwoCalls()
    {
        // Le choix d'outil n'est une vraie décision que si les trois cas existent.
        Dictionary<int, int> byCallCount = Sample.GroupBy(example => example.Turns.Count)
            .ToDictionary(group => group.Key, group => group.Count());

        Assert.Equal([0, 1, 2], byCallCount.Keys.Order());
        Assert.All(byCallCount.Values, count => Assert.True(count > 500, $"cas trop rare : {count} lignes"));
    }

    [Fact]
    public void TheSameIntent_SometimesCallsATool_SometimesNot()
    {
        // Sans cela, une simple table « intention → outil » ferait aussi bien que le modèle.
        foreach (AgentRecipe recipe in AgentRecipes.All.Where(recipe => recipe.Tools.Any(tool => !tool.IsAction)))
        {
            List<AgentExample> lines = [.. Sample.Where(example => example.Canonical.Intent == recipe.Intent.Name)];

            Assert.Contains(lines, example => example.Turns.Count == 0);
            Assert.Contains(lines, example => example.Turns.Count == recipe.Tools.Count);
        }
    }

    [Fact]
    public void AnActionTool_IsAlwaysCalled_WithTheValueOfTheRequest()
    {
        foreach (AgentExample example in Sample.Where(example => example.Canonical.Intent is "pomodoro_start"))
        {
            ToolTurn turn = Assert.Single(example.Turns);
            string minutes = ExampleFormat.ParseInput(example.Request).Fields.Text("min");

            Assert.Equal(minutes, turn.Call.Argument);
        }

        Assert.All(
            Sample.Where(example => example.Canonical.Intent is "pomodoro_stop"),
            example => Assert.Single(example.Turns));
    }

    [Fact]
    public void AToolIsCalled_ExactlyWhenItsValuesAreMissingFromTheRequest()
    {
        // LA règle que le modèle doit apprendre, vérifiée sur chaque ligne.
        foreach (AgentExample example in Sample)
        {
            AgentRecipe recipe = AgentRecipes.Find(example.Canonical.Intent)!;
            HashSet<string> inRequest = [.. ExampleFormat.ParseInput(example.Request).Fields.Select(field => field.Name)];
            List<string> expectedCalls = [.. recipe.Tools
                .Where(tool => tool.IsAction || !tool.ResultFields.Any(inRequest.Contains))
                .Select(tool => tool.Name)];

            // Mêmes outils, dans l'ordre de la recette (la météo avant le capteur pour aerer).
            Assert.Equal(expectedCalls, example.Turns.Select(turn => turn.Call.Name));
        }
    }

    [Fact]
    public void RequestAndResults_TogetherCarryExactlyTheCanonicalValues()
    {
        // Qu'une valeur arrive par la demande ou par un outil, c'est la même valeur : la règle
        // de l'intention (Classify) donne donc la même situation.
        foreach (AgentExample example in Sample)
        {
            List<Field> known = [.. ExampleFormat.ParseInput(example.Request).Fields];
            foreach (ToolTurn turn in example.Turns)
            {
                known.AddRange(AgentFormat.ParseResult(turn.Result));
            }

            IReadOnlyList<Field> canonical = ExampleFormat.ParseInput(example.Canonical.Input).Fields;
            Assert.Equal(canonical.OrderBy(field => field.Name), known.OrderBy(field => field.Name));

            IIntent intent = AgentRecipes.Find(example.Canonical.Intent)!.Intent;
            Assert.Equal(example.Canonical.Situation, intent.Classify(known));
        }
    }

    [Fact]
    public void EveryPhrase_CanBeDisplayedWithTheKnownValues()
    {
        foreach (AgentExample example in Sample)
        {
            bool accepted = MarkerFormatter.TryFormat(
                example.Canonical.Output, example.Canonical.Input, out string text, out string problem);

            Assert.True(accepted, $"{example.ToLine()} : {problem}");
            Assert.DoesNotContain('<', text);
        }
    }

    [Fact]
    public void Write_KeepsTheSameValuesOnTheSameSide_WithOrWithoutTool()
    {
        string directory = Path.Combine(Path.GetTempPath(), $"llmlab-agent-data-{Guid.NewGuid():N}");
        try
        {
            DatasetSummary summary = DatasetWriter.Write(Sample, directory);

            Assert.Equal(Sample.Count, summary.Lines.Values.Sum());
            Assert.True(summary.Lines[DatasetSplit.Test] > 0);

            // Pour chaque fichier, l'ensemble des « valeurs » (demande + résultats, triés) qu'il contient.
            Dictionary<DatasetSplit, HashSet<string>> valuesBySplit = [];
            foreach (DatasetSplit split in Enum.GetValues<DatasetSplit>())
            {
                valuesBySplit[split] = [.. File.ReadLines(Path.Combine(directory, DatasetWriter.FileNameOf(split)))
                    .Select(ValuesOf)];
            }

            // Aucune combinaison de valeurs du test n'apparaît à l'entraînement, même sous une
            // autre forme (donnée dans la demande d'un côté, rendue par un outil de l'autre).
            Assert.Empty(valuesBySplit[DatasetSplit.Test].Intersect(valuesBySplit[DatasetSplit.Train]));
            Assert.Empty(valuesBySplit[DatasetSplit.Validation].Intersect(valuesBySplit[DatasetSplit.Train]));
        }
        finally
        {
            Directory.Delete(directory, recursive: true);
        }

        static string ValuesOf(string line)
        {
            (string request, IReadOnlyList<ToolTurn> turns, _) = AgentFormat.ParseLine(line);
            (string intent, IReadOnlyList<Field> fields) = ExampleFormat.ParseInput(request);
            List<Field> all = [.. fields, .. turns.SelectMany(turn => AgentFormat.ParseResult(turn.Result))];
            return intent + ":" + string.Join(';', all.OrderBy(field => field.Name).Select(field => $"{field.Name}={field.Value}"));
        }
    }
}
