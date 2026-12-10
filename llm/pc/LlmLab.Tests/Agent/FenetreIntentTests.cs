using LlmLab.DatasetGenerator;
using LlmLab.DatasetGenerator.Agent;
using LlmLab.DatasetGenerator.Intents;

namespace LlmLab.Tests.Agent;

/// <summary>L'intention <c>fenetre</c> : le rappel d'une fenêtre restée ouverte.</summary>
public class FenetreIntentTests
{
    private static readonly string[] Words = ["quart", "demi"];

    [Fact]
    public void Situations_AreTheTwoDurations()
    {
        Assert.Equal(Words, new FenetreIntent().Situations);
    }

    [Theory]
    [InlineData("quart")]
    [InlineData("demi")]
    public void Classify_ReturnsTheDurationItself(string duration)
    {
        Field[] fields = [new("depuis", duration), new("temp", 19)];

        Assert.Equal(duration, new FenetreIntent().Classify(fields));
    }

    [Fact]
    public void Draw_ReachesBothDurations_WithATemperatureTheBoardCanGive()
    {
        var intent = new FenetreIntent();
        var random = new Random(1);
        HashSet<string> seen = [];

        for (int i = 0; i < 500; i++)
        {
            Scenario scenario = intent.Draw(random);
            Assert.Equal(scenario.Fields.Text("depuis"), scenario.Situation);
            Assert.InRange(scenario.Fields.Int("temp"), 5, 40);
            seen.Add(scenario.Situation);
        }

        Assert.Equal(Words.Order(), seen.Order());
    }

    [Fact]
    public void Recipe_NeedsNoTool()
    {
        // La carte dépose la demande avec ses deux valeurs : le modèle n'a rien à chercher.
        AgentRecipe? recipe = AgentRecipes.Find("fenetre");

        Assert.NotNull(recipe);
        Assert.Empty(recipe.Tools);
    }

    [Fact]
    public void Examples_CarryBothValuesInTheRequest_AndCallNothing()
    {
        PhraseBook phrases = PhraseBook.Load(Path.Combine(AppContext.BaseDirectory, "Templates"));
        var builder = new AgentDatasetBuilder([AgentRecipes.Find("fenetre")!], phrases);

        foreach (AgentExample example in builder.Generate(200, seed: 5))
        {
            Assert.Empty(example.Turns);
            Assert.Contains("depuis=", example.Request);
            Assert.Contains("temp=", example.Request);
            Assert.DoesNotContain(example.Canonical.Output, char.IsDigit);
        }
    }

    [Fact]
    public void Templates_AlwaysQuoteTheTemperature_AndSayTheDurationInWords()
    {
        PhraseBook phrases = PhraseBook.Load(Path.Combine(AppContext.BaseDirectory, "Templates"));

        foreach ((string duration, string words) in new[] { ("quart", "quart d'heure"), ("demi", "demi-heure") })
        {
            IReadOnlyList<string> templates = phrases.TemplatesOf("fenetre", duration);
            Assert.Equal(6, templates.Count);
            Assert.All(templates, template =>
            {
                Assert.Contains("<TEMP>", template);
                Assert.Contains(words, template);
                Assert.DoesNotContain(template, char.IsDigit);
            });
        }
    }
}
