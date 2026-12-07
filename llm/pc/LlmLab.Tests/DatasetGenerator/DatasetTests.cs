using System.Text.RegularExpressions;
using LlmLab.DatasetGenerator;
using LlmLab.DatasetGenerator.Intents;

namespace LlmLab.Tests.DatasetGenerator;

/// <summary>Tests sur les VRAIS fichiers de phrases (dossier Templates copié à côté des tests).</summary>
public class DatasetTests
{
    private static readonly PhraseBook Phrases =
        PhraseBook.Load(Path.Combine(AppContext.BaseDirectory, "Templates"));

    private static DatasetBuilder NewBuilder() => new(IntentCatalog.All, Phrases);

    [Fact]
    public void Templates_PassTheChecker()
    {
        // Assert.Empty affiche la liste des problèmes si elle n'est pas vide.
        Assert.Empty(TemplateChecker.Check(IntentCatalog.All, Phrases));
    }

    [Fact]
    public void TemplateChecker_ReportsMissingUnknownAndInvalidSections()
    {
        var book = new PhraseBook();
        book.AddFile("pomodoro_start",
        [
            "[premier]", "Top <MIN>.", "Go <MIN>.", "Un <MIN>.", "Deux <MIN>.", "Trois <MIN>.",
            "[suite]", "Dans 10 minutes.",              // chiffre + moins de 5 phrases
            "[beaucou]", "Encore <MIN>.",               // faute de frappe : [beaucoup] manque
        ]);

        List<string> problems = TemplateChecker.Check([new PomodoroStartIntent()], book);

        Assert.Contains(problems, problem => problem.Contains("[beaucou]"));
        Assert.Contains(problems, problem => problem.Contains("[beaucoup] manquante"));
        Assert.Contains(problems, problem => problem.Contains("chiffre"));
        Assert.Contains(problems, problem => problem.Contains("au moins"));
        Assert.DoesNotContain(problems, problem => problem.Contains("[premier]"));
    }

    [Fact]
    public void Generate_SameSeed_GivesSameExamples()
    {
        List<Example> first = [.. NewBuilder().Generate(2_000, seed: 5)];
        List<Example> second = [.. NewBuilder().Generate(2_000, seed: 5)];
        List<Example> other = [.. NewBuilder().Generate(2_000, seed: 6)];

        Assert.Equal(first, second);
        Assert.NotEqual(first, other);
    }

    [Fact]
    public void Generate_Seed42_StartsWithTheKnownLines()
    {
        // Verrou : un modèle est entraîné sur le corpus de la graine 42. Si ce test casse, c'est
        // qu'un changement (ordre des tirages, gabarits, plages, liste des intentions) a modifié
        // le corpus : test.txt n'est alors plus « jamais vu » pour un modèle déjà entraîné, il
        // faut le refaire. Ne mettre ces lignes à jour qu'en connaissance de cause.
        string[] lines = [.. NewBuilder().Generate(3, seed: 42).Select(example => example.ToLine())];

        Assert.Equal(
        [
            "<intent=air_etat;temp=9;hum=54;cov=bas> Tout va bien côté air. <TEMP> et <HUM> d'humidité.",
            "<intent=sortie;meteo=nuages;temp_ext=30> Il fait chaud dehors, <TEMP_EXT>. Reste à l'ombre.",
            "<intent=pomodoro_stop;raison=fin;pomodoros=1;pause=25> Et voilà ! Ça fait <POMODOROS> aujourd'hui. Pause de <PAUSE>.",
        ], lines);
    }

    [Fact]
    public void Generate_EveryLineFollowsTheFormat()
    {
        // Une entrée entre chevrons, une espace, puis une phrase sans chiffre ni accolade restante.
        var lineFormat = new Regex(@"^<intent=[a-z_]+(;[a-z_]+=[a-z0-9-]+)*> [^0-9{}|\r\n]+$");
        foreach (Example example in NewBuilder().Generate(20_000, seed: 5))
        {
            Assert.Matches(lineFormat, example.ToLine());
            // Une phrase commence par une majuscule ou par un marqueur (piège des variantes vides en tête).
            Assert.True(char.IsUpper(example.Output[0]) || example.Output[0] == '<', example.Output);
            Assert.Null(Markers.FindProblem(example.Output, ["<MIN>", "<PAUSE>", "<POMODOROS>", "<TEMP>", "<TEMP_EXT>", "<HUM>"]));
        }
    }

    [Fact]
    public void Generate_CoversEveryIntentAndSituation()
    {
        var seen = new HashSet<(string, string)>();
        foreach (Example example in NewBuilder().Generate(20_000, seed: 5))
        {
            seen.Add((example.Intent, example.Situation));
        }

        int expected = IntentCatalog.All.Sum(intent => intent.Situations.Count);
        Assert.Equal(expected, seen.Count);
    }

    [Fact]
    public void Plan_KeepsEverySituationInTrain_AndHoldsOutAboutFivePercent()
    {
        List<Example> examples = [.. NewBuilder().Generate(50_000, seed: 5)];
        IReadOnlyDictionary<string, DatasetSplit> plan = SplitPlanner.Plan(examples);

        // Chaque situation a au moins une entrée à l'entraînement.
        var trained = examples.Where(example => plan[example.Input] == DatasetSplit.Train)
            .Select(example => (example.Intent, example.Situation)).ToHashSet();
        Assert.Equal(IntentCatalog.All.Sum(intent => intent.Situations.Count), trained.Count);

        // Chaque intention a des entrées de validation et de test.
        foreach (IIntent intent in IntentCatalog.All)
        {
            Assert.Contains(examples, e => e.Intent == intent.Name && plan[e.Input] == DatasetSplit.Validation);
            Assert.Contains(examples, e => e.Intent == intent.Name && plan[e.Input] == DatasetSplit.Test);
        }

        double testShare = plan.Values.Count(split => split == DatasetSplit.Test) / (double)plan.Count;
        Assert.InRange(testShare, 0.03, 0.07);
    }

    [Fact]
    public void Plan_SmallSituation_StaysEntirelyInTrain()
    {
        // 9 entrées différentes : sous le seuil de 10, rien n'est mis de côté.
        List<Example> examples = [.. Enumerable.Range(1, 9)
            .Select(n => new Example("pomodoro_start", "premier", $"<intent=pomodoro_start;min={n};pomodoros=0>", "Top."))];

        Assert.All(SplitPlanner.Plan(examples).Values, split => Assert.Equal(DatasetSplit.Train, split));
    }

    [Fact]
    public void Plan_SameInputWithTwoSituations_Throws()
    {
        Example[] examples =
        [
            new("meteo", "pluie", "<intent=meteo;meteo=pluie;temp_ext=9>", "Top."),
            new("meteo", "neige", "<intent=meteo;meteo=pluie;temp_ext=9>", "Top."),
        ];

        Assert.Throws<InvalidOperationException>(() => SplitPlanner.Plan(examples));
    }

    [Fact]
    public void Write_ProducesThreeFilesWithoutSharedInput_InUtf8WithoutBomAndLfLineEndings()
    {
        string directory = Path.Combine(Path.GetTempPath(), "llmlab-dataset-" + Guid.NewGuid().ToString("N"));
        try
        {
            DatasetSummary summary = DatasetWriter.Write(NewBuilder().Generate(20_000, seed: 5), directory);

            var inputsBySplit = new Dictionary<DatasetSplit, HashSet<string>>();
            foreach (DatasetSplit split in Enum.GetValues<DatasetSplit>())
            {
                byte[] bytes = File.ReadAllBytes(Path.Combine(directory, DatasetWriter.FileNameOf(split)));
                Assert.False(bytes.AsSpan().StartsWith<byte>([0xEF, 0xBB, 0xBF]), "Le fichier commence par un BOM.");
                Assert.DoesNotContain((byte)'\r', bytes);

                string[] lines = File.ReadAllLines(Path.Combine(directory, DatasetWriter.FileNameOf(split)));
                Assert.Equal(summary.Lines[split], lines.Length);

                // L'entrée est tout ce qui précède le premier « > ».
                inputsBySplit[split] = [.. lines.Select(line => line[..(line.IndexOf('>') + 1)])];
                Assert.Equal(summary.DistinctInputs[split], inputsBySplit[split].Count);
            }

            Assert.Equal(20_000, summary.Lines.Values.Sum());
            Assert.Empty(inputsBySplit[DatasetSplit.Train].Intersect(inputsBySplit[DatasetSplit.Test]));
            Assert.Empty(inputsBySplit[DatasetSplit.Train].Intersect(inputsBySplit[DatasetSplit.Validation]));
            Assert.Empty(inputsBySplit[DatasetSplit.Validation].Intersect(inputsBySplit[DatasetSplit.Test]));
        }
        finally
        {
            Directory.Delete(directory, recursive: true);
        }
    }
}
