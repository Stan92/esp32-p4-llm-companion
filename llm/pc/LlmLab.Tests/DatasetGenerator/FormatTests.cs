using LlmLab.DatasetGenerator;

namespace LlmLab.Tests.DatasetGenerator;

public class ExampleFormatTests
{
    [Fact]
    public void FormatInput_WritesIntentThenFieldsInOrder()
    {
        string input = ExampleFormat.FormatInput("sortie", [new Field("meteo", "pluie"), new Field("temp_ext", -3)]);

        Assert.Equal("<intent=sortie;meteo=pluie;temp_ext=-3>", input);
    }

    [Fact]
    public void FormatInput_WithoutField_WritesOnlyTheIntent()
    {
        Assert.Equal("<intent=meteo>", ExampleFormat.FormatInput("meteo", []));
    }

    [Theory]
    [InlineData("a;b")]
    [InlineData("a=b")]
    [InlineData("a b")]
    [InlineData("a>")]
    [InlineData("")]
    public void FormatInput_ReservedCharacterInValue_Throws(string value)
    {
        Assert.Throws<ArgumentException>(() => ExampleFormat.FormatInput("meteo", [new Field("meteo", value)]));
    }

    [Fact]
    public void ParseInput_IsTheInverseOfFormatInput()
    {
        (string intent, IReadOnlyList<Field> fields) = ExampleFormat.ParseInput("<intent=sortie;meteo=pluie;temp_ext=-3>");

        Assert.Equal("sortie", intent);
        Assert.Equal([new Field("meteo", "pluie"), new Field("temp_ext", "-3")], fields);
        Assert.Equal("<intent=sortie;meteo=pluie;temp_ext=-3>", ExampleFormat.FormatInput(intent, fields));
    }

    [Theory]
    [InlineData("intent=sortie")]
    [InlineData("<intent=sortie")]
    [InlineData("<intent=>")]
    [InlineData("<intent=sortie;meteo>")]
    [InlineData("<intent=sortie;=pluie>")]
    [InlineData("<intent=sortie;meteo=>")]
    public void ParseInput_Malformed_Throws(string input)
    {
        Assert.Throws<FormatException>(() => ExampleFormat.ParseInput(input));
    }

    [Fact]
    public void FieldList_IntAndText_ReadByName()
    {
        Field[] fields = [new("meteo", "pluie"), new("temp_ext", -3)];

        Assert.Equal("pluie", fields.Text("meteo"));
        Assert.Equal(-3, fields.Int("temp_ext"));
        Assert.Throws<KeyNotFoundException>(() => fields.Int("hum"));
        Assert.Throws<FormatException>(() => fields.Int("meteo"));
    }

    [Fact]
    public void Example_ToLine_JoinsInputAndOutputWithOneSpace()
    {
        var example = new Example("pomodoro_start", "premier", "<intent=pomodoro_start;min=25>", "Pomodoro lancé : <MIN>.");

        Assert.Equal("<intent=pomodoro_start;min=25> Pomodoro lancé : <MIN>.", example.ToLine());
    }

    [Fact]
    public void Field_Marker_IsTheUpperCaseNameBetweenAngleBrackets()
    {
        Assert.Equal("<TEMP_EXT>", new Field("temp_ext", 9).Marker);
    }
}

public class MarkersTests
{
    [Fact]
    public void Find_ReturnsMarkersInOrder()
    {
        Assert.Equal(["<TEMP>", "<HUM>"], Markers.Find("Il fait <TEMP>, humidité à <HUM>."));
    }

    [Fact]
    public void FindProblem_ValidPhrase_ReturnsNull()
    {
        Assert.Null(Markers.FindProblem("Il fait <TEMP> ici.", ["<TEMP>", "<HUM>"]));
    }

    [Theory]
    [InlineData("Il fait 22 degrés.")]          // chiffre
    [InlineData("Il fait <TEMP_EXT> dehors.")]  // marqueur sans champ correspondant
    [InlineData("Il fait <temp> ici.")]         // marqueur en minuscules
    [InlineData("Il fait <TEMP ici.")]          // chevron non fermé
    public void FindProblem_InvalidPhrase_DescribesTheProblem(string phrase)
    {
        Assert.NotNull(Markers.FindProblem(phrase, ["<TEMP>"]));
    }
}

public class StableHashTests
{
    // Valeurs de référence publiques de FNV-1a 32 bits.
    [Theory]
    [InlineData("", 0x811C9DC5u)]
    [InlineData("a", 0xE40C292Cu)]
    [InlineData("foobar", 0xBF9CF968u)]
    public void Fnv1a_MatchesKnownValues(string text, uint expected)
    {
        Assert.Equal(expected, StableHash.Fnv1a(text));
    }
}
