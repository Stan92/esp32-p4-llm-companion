using LlmLab.DatasetGenerator;

namespace LlmLab.Tests.DatasetGenerator;

public class SpintaxTests
{
    [Fact]
    public void Expand_WithoutGroup_ReturnsTheTextUnchanged()
    {
        Assert.Equal("Il pleut.", Spintax.Expand("Il pleut.", new Random(1)));
    }

    [Fact]
    public void Expand_PicksOneAlternativePerGroup()
    {
        var random = new Random(1);
        var seen = new HashSet<string>();
        for (int i = 0; i < 200; i++)
        {
            seen.Add(Spintax.Expand("{Bravo|Bien joué}, c'est {fini|terminé} !", random));
        }

        // 2 x 2 variantes, toutes atteintes, et rien d'autre.
        Assert.Equal(
            ["Bien joué, c'est fini !", "Bien joué, c'est terminé !", "Bravo, c'est fini !", "Bravo, c'est terminé !"],
            seen.Order(StringComparer.Ordinal));
    }

    [Fact]
    public void Expand_AcceptsAnEmptyAlternative()
    {
        var random = new Random(1);
        var seen = new HashSet<string>();
        for (int i = 0; i < 100; i++)
        {
            seen.Add(Spintax.Expand("Bravo{ Stan|} !", random));
        }

        Assert.Equal(["Bravo !", "Bravo Stan !"], seen.Order(StringComparer.Ordinal));
    }

    [Fact]
    public void Expand_KeepsMarkersInsideGroups()
    {
        Assert.Equal("Orage, <TEMP_EXT>.", Spintax.Expand("Orage{, <TEMP_EXT>}.", new Random(1)));
    }

    [Theory]
    [InlineData("Il pleut.", 1)]
    [InlineData("{a|b|c}", 3)]
    [InlineData("{a|b} et {c|d|}", 6)]
    public void CountVariants_MultipliesGroupSizes(string template, long expected)
    {
        Assert.Equal(expected, Spintax.CountVariants(template));
    }

    [Theory]
    [InlineData("Bravo {Stan")]
    [InlineData("Bravo Stan}")]
    [InlineData("{a|{b|c}}")]
    public void Expand_MalformedBraces_Throws(string template)
    {
        Assert.Throws<FormatException>(() => Spintax.Expand(template, new Random(1)));
    }
}

public class SpintaxExpandAllTests
{
    [Fact]
    public void ExpandAll_ReturnsEveryCombination()
    {
        Assert.Equal(
            ["Bien joué !", "Bien joué, Stan !", "Bravo !", "Bravo, Stan !"],
            LlmLab.DatasetGenerator.Spintax.ExpandAll("{Bravo|Bien joué}{, Stan|} !").Order(StringComparer.Ordinal));
    }

    [Fact]
    public void ExpandAll_WithoutGroup_ReturnsTheTextAlone()
    {
        Assert.Equal(["Il pleut."], LlmLab.DatasetGenerator.Spintax.ExpandAll("Il pleut."));
    }
}
