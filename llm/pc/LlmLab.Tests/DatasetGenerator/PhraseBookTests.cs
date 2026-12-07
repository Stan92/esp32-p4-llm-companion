using LlmLab.DatasetGenerator;

namespace LlmLab.Tests.DatasetGenerator;

public class PhraseBookTests
{
    [Fact]
    public void AddFile_ReadsSectionsAndSkipsCommentsAndBlankLines()
    {
        var book = new PhraseBook();
        book.AddFile("sortie",
        [
            "# commentaire",
            "[pluie]",
            "Prends un parapluie !",
            "",
            "  Il pleut.  ",
            "[froid]",
            "Couvre-toi.",
        ]);

        Assert.Equal(["pluie", "froid"], book.SituationsOf("sortie"));
        Assert.Equal(["Prends un parapluie !", "Il pleut."], book.TemplatesOf("sortie", "pluie"));
        Assert.Equal(["Couvre-toi."], book.TemplatesOf("sortie", "froid"));
    }

    [Fact]
    public void AddFile_PhraseBeforeAnySection_Throws()
    {
        var book = new PhraseBook();
        Assert.Throws<FormatException>(() => book.AddFile("sortie", ["Il pleut."]));
    }

    [Fact]
    public void AddFile_DuplicateSection_Throws()
    {
        var book = new PhraseBook();
        Assert.Throws<FormatException>(() => book.AddFile("sortie", ["[pluie]", "Il pleut.", "[pluie]", "Ça mouille."]));
    }

    [Fact]
    public void AddFile_MalformedBraces_ThrowsWithLineNumber()
    {
        var book = new PhraseBook();
        var exception = Assert.Throws<FormatException>(() => book.AddFile("sortie", ["[pluie]", "Il {pleut."]));
        Assert.Contains("ligne 2", exception.Message);
    }

    [Fact]
    public void TemplatesOf_UnknownSituation_Throws()
    {
        var book = new PhraseBook();
        book.AddFile("sortie", ["[pluie]", "Il pleut."]);

        Assert.Throws<KeyNotFoundException>(() => book.TemplatesOf("sortie", "grele"));
    }

    [Fact]
    public void Pick_ReturnsATemplateOfTheSituation()
    {
        var book = new PhraseBook();
        book.AddFile("sortie", ["[pluie]", "Il pleut.", "Ça mouille."]);

        Assert.Contains(book.Pick("sortie", "pluie", new Random(3)), new[] { "Il pleut.", "Ça mouille." });
    }
}
