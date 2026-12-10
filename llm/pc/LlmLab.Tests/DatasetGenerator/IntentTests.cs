using LlmLab.DatasetGenerator;
using LlmLab.DatasetGenerator.Intents;

namespace LlmLab.Tests.DatasetGenerator;

public class IntentTests
{
    /// <summary>Fournit chaque intention du catalogue comme cas de test ([MemberData]).</summary>
    public static TheoryData<string> IntentNames => [.. IntentCatalog.All.Select(intent => intent.Name)];

    private static IIntent Get(string name) => IntentCatalog.All.Single(intent => intent.Name == name);

    [Fact]
    public void Catalog_HasSevenIntentsWithDistinctNames()
    {
        Assert.Equal(7, IntentCatalog.All.Count);
        Assert.Equal(7, IntentCatalog.All.Select(intent => intent.Name).Distinct().Count());
    }

    [Theory]
    [MemberData(nameof(IntentNames))]
    public void Draw_ReturnsOnlyDeclaredSituations_AndReachesAllOfThem(string name)
    {
        IIntent intent = Get(name);
        var random = new Random(7);
        var seen = new HashSet<string>();
        for (int i = 0; i < 20_000; i++)
        {
            seen.Add(intent.Draw(random).Situation);
        }

        Assert.Equal(intent.Situations.Order(StringComparer.Ordinal), seen.Order(StringComparer.Ordinal));
    }

    [Theory]
    [MemberData(nameof(IntentNames))]
    public void Draw_SameInputAlwaysGivesSameSituation(string name)
    {
        // Sinon le jeu de données se contredirait : mêmes champs, phrases opposées.
        IIntent intent = Get(name);
        var random = new Random(7);
        var situationOfInput = new Dictionary<string, string>();
        for (int i = 0; i < 20_000; i++)
        {
            Scenario scenario = intent.Draw(random);
            string input = ExampleFormat.FormatInput(intent.Name, scenario.Fields);
            if (situationOfInput.TryGetValue(input, out string? known))
            {
                Assert.Equal(known, scenario.Situation);
            }
            else
            {
                situationOfInput.Add(input, scenario.Situation);
            }
        }
    }

    [Theory]
    [MemberData(nameof(IntentNames))]
    public void Classify_AgreesWithDraw(string name)
    {
        // Draw et Classify sont la même règle vue des deux côtés : générateur et banc d'évaluation.
        IIntent intent = Get(name);
        var random = new Random(11);
        for (int i = 0; i < 5_000; i++)
        {
            Scenario scenario = intent.Draw(random);
            Assert.Equal(scenario.Situation, intent.Classify(scenario.Fields));
        }
    }

    [Theory]
    [InlineData(30, 50, "haut", "chaud_charge")] // l'air chargé passe avant tout
    [InlineData(22, 20, "haut", "charge")]
    [InlineData(30, 20, "bas", "sec")]            // puis l'humidité
    [InlineData(15, 75, "moyen", "humide")]
    [InlineData(27, 50, "bas", "chaud")]          // puis la température (seuils compris)
    [InlineData(17, 50, "bas", "froid")]
    [InlineData(22, 30, "bas", "rien")]
    [InlineData(22, 70, "moyen", "rien")]
    public void AirConseil_Classify_FollowsThePriorityOrder(int temp, int hum, string cov, string expected)
    {
        Assert.Equal(expected, AirConseilIntent.Classify(temp, hum, cov));
    }

    [Theory]
    [InlineData(27, 20, "chaud")]       // la température passe avant l'humidité
    [InlineData(17, 80, "froid")]
    [InlineData(22, 29, "sec")]
    [InlineData(22, 71, "humide")]
    [InlineData(22, 50, "confortable")]
    public void Confort_Classify_PutsTemperatureFirst(int temp, int hum, string expected)
    {
        Assert.Equal(expected, ConfortIntent.Classify(temp, hum));
    }

    [Fact]
    public void Sortie_WeatherKindWinsOverTemperature()
    {
        var intent = new SortieIntent();
        var random = new Random(7);
        for (int i = 0; i < 5_000; i++)
        {
            Scenario scenario = intent.Draw(random);
            string meteo = scenario.Fields.Single(field => field.Name == "meteo").Value;
            int tempExt = int.Parse(scenario.Fields.Single(field => field.Name == "temp_ext").Value);

            string expected = meteo is "soleil" or "nuages" or "nuit"
                ? tempExt <= 5 ? "froid" : tempExt >= 28 ? "chaud" : "doux"
                : meteo;
            Assert.Equal(expected, scenario.Situation);
        }
    }

    [Fact]
    public void Weather_SnowIsNeverWarm()
    {
        var intent = new MeteoIntent();
        var random = new Random(7);
        for (int i = 0; i < 5_000; i++)
        {
            Scenario scenario = intent.Draw(random);
            if (scenario.Situation == "neige")
            {
                Assert.True(int.Parse(scenario.Fields[1].Value) <= 3);
            }
        }
    }
}
