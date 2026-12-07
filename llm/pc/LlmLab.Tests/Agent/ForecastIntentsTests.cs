using LlmLab.DatasetGenerator;
using LlmLab.DatasetGenerator.Agent;
using LlmLab.DatasetGenerator.Intents;

namespace LlmLab.Tests.Agent;

/// <summary>Les deux intentions des prévisions : <c>prevision</c> (demain) et <c>parapluie</c> (risque de pluie).</summary>
public class ForecastIntentsTests
{
    [Theory]
    [InlineData(0, "sec")]
    [InlineData(29, "sec")]
    [InlineData(30, "incertain")]
    [InlineData(59, "incertain")]
    [InlineData(60, "pluie")]
    [InlineData(100, "pluie")]
    public void ParapluieClassify_FollowsTheTwoThresholds(int risque, string expected)
    {
        Assert.Equal(expected, ParapluieIntent.Classify(risque));
    }

    [Fact]
    public void ParapluieDraw_StaysBetween0And100()
    {
        var intent = new ParapluieIntent();
        var random = new Random(1);
        for (int i = 0; i < 2000; i++)
        {
            Scenario scenario = intent.Draw(random);
            Assert.InRange(scenario.Fields.Int("risque"), 0, 100);
            Assert.Equal(intent.Classify(scenario.Fields), scenario.Situation);
        }
    }

    [Fact]
    public void PrevisionClassify_IsTheWeatherWord()
    {
        var intent = new PrevisionIntent();
        Field[] fields = [new("demain", "neige"), new("temp_min", -4), new("temp_max", 1)];
        Assert.Equal("neige", intent.Classify(fields));
    }

    [Fact]
    public void PrevisionDraw_KeepsTheMinimumUnderTheMaximumAndInsideTheKnownRange()
    {
        var intent = new PrevisionIntent();
        var random = new Random(1);
        for (int i = 0; i < 5000; i++)
        {
            Scenario scenario = intent.Draw(random);
            int low = scenario.Fields.Int("temp_min");
            int high = scenario.Fields.Int("temp_max");

            // Mêmes bornes que la température extérieure : c'est ce que la carte devra respecter.
            Assert.InRange(low, -20, 45);
            Assert.InRange(high, -20, 45);
            Assert.True(low <= high, $"minimale {low} au-dessus de la maximale {high}");
            Assert.Contains(scenario.Situation, intent.Situations);
        }
    }

    [Fact]
    public void TheTwoIntentsReadTheirValuesFromTheirOwnTools()
    {
        AgentRecipe? prevision = AgentRecipes.Find("prevision");
        AgentRecipe? parapluie = AgentRecipes.Find("parapluie");

        Assert.NotNull(prevision);
        Assert.NotNull(parapluie);
        Assert.Equal(["get_forecast"], prevision.Tools.Select(tool => tool.Name));
        Assert.Equal(["get_rain"], parapluie.Tools.Select(tool => tool.Name));
        Assert.False(ToolCatalog.GetForecast.IsAction);
        Assert.False(ToolCatalog.GetRain.IsAction);
    }

    [Theory]
    [InlineData("Demain, de la pluie : entre <TEMP_MIN> et <TEMP_MAX>.", "Demain, de la pluie : entre -2 degrés et 1 degré.")]
    public void MarkerFormatter_KnowsTheForecastMarkers(string phrase, string expected)
    {
        Field[] fields = [new("demain", "pluie"), new("temp_min", -2), new("temp_max", 1)];
        Assert.True(MarkerFormatter.TryFormat(phrase, fields, out string text, out string problem), problem);
        Assert.Equal(expected, text);
    }

    [Fact]
    public void MarkerFormatter_WritesTheRainRiskAsAPercentage()
    {
        Field[] fields = [new("risque", 80)];
        Assert.True(MarkerFormatter.TryFormat("Risque de pluie : <RISQUE>.", fields, out string text, out string problem), problem);
        Assert.Equal("Risque de pluie : 80 %.", text);
    }
}
