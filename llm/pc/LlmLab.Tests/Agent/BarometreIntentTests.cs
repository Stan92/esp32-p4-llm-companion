using LlmLab.DatasetGenerator;
using LlmLab.DatasetGenerator.Agent;
using LlmLab.DatasetGenerator.Intents;

namespace LlmLab.Tests.Agent;

/// <summary>L'intention <c>barometre</c> : la tendance de la pression mesurée par la carte.</summary>
public class BarometreIntentTests
{
    private static readonly string[] Words = ["chute", "baisse", "stable", "hausse", "bond"];

    [Fact]
    public void Situations_AreTheFiveTendencies()
    {
        Assert.Equal(Words, new BarometreIntent().Situations);
    }

    [Theory]
    [InlineData("chute")]
    [InlineData("baisse")]
    [InlineData("stable")]
    [InlineData("hausse")]
    [InlineData("bond")]
    public void Classify_ReturnsTheTendencyItself(string tendency)
    {
        Assert.Equal(tendency, new BarometreIntent().Classify([new Field("tendance", tendency)]));
    }

    [Fact]
    public void Draw_ReachesEveryTendency_AndOnlyThose()
    {
        var intent = new BarometreIntent();
        var random = new Random(1);
        HashSet<string> seen = [];

        for (int i = 0; i < 500; i++)
        {
            Scenario scenario = intent.Draw(random);
            Assert.Equal(scenario.Fields.Text("tendance"), scenario.Situation);
            seen.Add(scenario.Situation);
        }

        Assert.Equal(Words.Order(), seen.Order());
    }

    [Fact]
    public void Recipe_ReadsThePressureWithOneReadingTool()
    {
        AgentRecipe? recipe = AgentRecipes.Find("barometre");

        Assert.NotNull(recipe);
        Assert.Equal(["get_pressure"], recipe.Tools.Select(tool => tool.Name));
        Assert.False(ToolCatalog.GetPressure.IsAction);
        Assert.Equal(["tendance"], ToolCatalog.GetPressure.ResultFields);
        Assert.Same(ToolCatalog.GetPressure, ToolCatalog.Find("get_pressure"));
    }

    [Fact]
    public void Templates_NeverContainADigitOrAMarker()
    {
        // Le baromètre ne cite aucun nombre : la pression elle-même est affichée par le code.
        PhraseBook phrases = PhraseBook.Load(Path.Combine(AppContext.BaseDirectory, "Templates"));

        foreach (string tendency in Words)
        {
            IReadOnlyList<string> templates = phrases.TemplatesOf("barometre", tendency);
            Assert.Equal(6, templates.Count);
            Assert.All(templates, template =>
            {
                Assert.DoesNotContain('<', template);
                Assert.DoesNotContain(template, char.IsDigit);
            });
        }
    }
}
