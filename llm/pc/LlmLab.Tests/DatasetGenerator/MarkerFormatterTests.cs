using LlmLab.DatasetGenerator;
using LlmLab.DatasetGenerator.Intents;

namespace LlmLab.Tests.DatasetGenerator;

public class MarkerFormatterTests
{
    // L'espace insécable entre le nombre et l'unité, invisible à l'œil : on la nomme.
    private const string Nbsp = " ";

    /// <summary>Raccourci : remplace les marqueurs et vérifie que la phrase est acceptée.</summary>
    private static string Format(string phrase, string input)
    {
        Assert.True(MarkerFormatter.TryFormat(phrase, input, out string text, out string problem), problem);
        return text;
    }

    // ---- L'accord de chaque marqueur ---------------------------------------------------

    [Theory]
    [InlineData("0", "0 degré")]
    [InlineData("1", "1 degré")]
    [InlineData("2", "2 degrés")]
    [InlineData("22", "22 degrés")]
    [InlineData("-1", "-1 degré")]
    [InlineData("-3", "-3 degrés")]
    public void Temperature_AgreesWithTheValue(string value, string expected)
    {
        // Replace(' ', …) : les attendus sont écrits avec une espace ordinaire, plus lisible.
        Assert.Equal(expected.Replace(" ", Nbsp), Format("<TEMP>", $"<intent=confort;temp={value};hum=50>"));
        Assert.Equal(expected.Replace(" ", Nbsp), Format("<TEMP_EXT>", $"<intent=meteo;meteo=pluie;temp_ext={value}>"));
    }

    [Theory]
    [InlineData("0", "0 %")]
    [InlineData("1", "1 %")]
    [InlineData("45", "45 %")]
    public void Humidity_NeverTakesAPlural(string value, string expected)
    {
        Assert.Equal(expected.Replace(" ", Nbsp), Format("<HUM>", $"<intent=confort;temp=20;hum={value}>"));
    }

    [Theory]
    [InlineData("MIN", "min", "1", "1 minute")]
    [InlineData("MIN", "min", "25", "25 minutes")]
    [InlineData("PAUSE", "pause", "1", "1 minute")]
    [InlineData("PAUSE", "pause", "5", "5 minutes")]
    [InlineData("POMODOROS", "pomodoros", "1", "1 Pomodoro")]
    [InlineData("POMODOROS", "pomodoros", "3", "3 Pomodoros")]
    public void Counts_AgreeWithTheValue(string marker, string field, string value, string expected)
    {
        Assert.Equal(expected.Replace(" ", Nbsp), Format($"<{marker}>", $"<intent=x;{field}={value}>"));
    }

    [Fact]
    public void Zero_UsesAWordInsteadOfADigit()
    {
        Assert.Equal("Compteur du jour : aucun Pomodoro.",
            Format("Compteur du jour : <POMODOROS>.", "<intent=pomodoro_stop;raison=abandon;pomodoros=0>"));
    }

    [Theory]
    [InlineData("<POMODOROS> au compteur.", "Aucun Pomodoro au compteur.")]            // tout début
    [InlineData("Voilà. <POMODOROS> pour l'instant.", "Voilà. Aucun Pomodoro pour l'instant.")]
    [InlineData("Arrêté ! <POMODOROS>.", "Arrêté ! Aucun Pomodoro.")]
    [InlineData("Compteur : <POMODOROS>.", "Compteur : aucun Pomodoro.")]            // après « : », pas de majuscule
    [InlineData("Et <POMODOROS>.", "Et aucun Pomodoro.")]
    public void Zero_TakesACapitalOnlyAtSentenceStart(string phrase, string expected)
    {
        Assert.Equal(expected, Format(phrase, "<intent=pomodoro_stop;raison=abandon;pomodoros=0>"));
    }

    // ---- La phrase entière --------------------------------------------------------------

    [Fact]
    public void TryFormat_ReplacesEveryMarkerAndKeepsTheRest()
    {
        string text = Format("<TEMP> et <HUM> d'humidité : tout est correct.", "<intent=air_conseil;temp=22;hum=45;cov=bas>");

        Assert.Equal($"22{Nbsp}degrés et 45{Nbsp}% d'humidité : tout est correct.", text);
    }

    [Fact]
    public void TryFormat_SameMarkerTwice_ReplacesBoth()
    {
        Assert.Equal($"3{Nbsp}minutes, oui, 3{Nbsp}minutes.", Format("<MIN>, oui, <MIN>.", "<intent=pomodoro_start;min=3>"));
    }

    [Fact]
    public void TryFormat_WithoutMarker_ReturnsThePhraseUnchanged()
    {
        Assert.Equal("Compris, j'arrête le Pomodoro.", Format("Compris, j'arrête le Pomodoro.", "<intent=pomodoro_stop;raison=abandon;pomodoros=0>"));
    }

    // ---- Le garde-fou -------------------------------------------------------------------

    [Theory]
    [InlineData("Il fait 22 degrés.", "chiffre")]                // chiffre inventé par le modèle
    [InlineData("Il fait <METEO> dehors.", "inconnu")]           // marqueur sans règle
    [InlineData("Il fait <TEMP_EXT> dehors.", "manque")]         // règle connue, valeur absente de l'entrée
    [InlineData("Il fait <temp> ici.", "mal écrit")]             // minuscules
    [InlineData("Il fait <> ici.", "mal écrit")]
    [InlineData("Il fait <TEMP ici.", "chevron")]                // jamais refermé
    [InlineData("Il fait TEMP> ici.", "chevron")]                // jamais ouvert
    public void TryFormat_RefusesAPhraseItCannotTrust(string phrase, string expectedProblem)
    {
        bool accepted = MarkerFormatter.TryFormat(phrase, "<intent=confort;temp=22;hum=45>", out string text, out string problem);

        Assert.False(accepted);
        Assert.Empty(text);
        Assert.Contains(expectedProblem, problem);
    }

    [Theory]
    [InlineData("<intent=confort;temp=chaud>")]     // pas un nombre
    [InlineData("<intent=confort;temp=12345>")]     // trop de chiffres : valeur aberrante
    [InlineData("<intent=confort;temp=+5>")]
    [InlineData("intent=confort;temp=22")]          // entrée mal formée
    public void TryFormat_RefusesAnUnusableValue(string input)
    {
        Assert.False(MarkerFormatter.TryFormat("Il fait <TEMP>.", input, out _, out string problem));
        Assert.NotEmpty(problem);
    }

    [Fact]
    public void TryFormat_RefusesANegativeCount()
    {
        // -3 degrés a un sens, -3 Pomodoros non.
        Assert.False(MarkerFormatter.TryFormat("<POMODOROS>.", "<intent=pomodoro_stop;raison=abandon;pomodoros=-3>", out _, out _));
        Assert.True(MarkerFormatter.TryFormat("<TEMP>.", "<intent=confort;temp=-3;hum=40>", out _, out _));
    }

    // ---- Sur les vraies phrases du corpus -----------------------------------------------

    [Fact]
    public void EveryCorpusPhrase_IsAccepted_AndLeavesNoMarker()
    {
        // Les mêmes phrases que celles qui ont entraîné le modèle : si l'une d'elles était
        // refusée, la carte refuserait une réponse juste.
        var phrases = PhraseBook.Load(Path.Combine(AppContext.BaseDirectory, "Templates"));
        var builder = new DatasetBuilder(IntentCatalog.All, phrases);

        foreach (Example example in builder.Generate(20_000, seed: 7))
        {
            bool accepted = MarkerFormatter.TryFormat(example.Output, example.Input, out string text, out string problem);

            Assert.True(accepted, $"{example.Input} {example.Output} : {problem}");
            Assert.DoesNotContain('<', text);
            Assert.DoesNotContain('>', text);
            // Tout chiffre de la phrase finale vient d'un champ de l'entrée.
            Assert.All(text.Where(char.IsDigit), digit => Assert.Contains(digit, example.Input));
        }
    }
}

public class MarkerLogCheckerTests
{
    [Fact]
    public void Check_IgnoresOtherLines_AndAcceptsMatchingOnes()
    {
        string[] log =
        [
            "I (312) companion: Bonjour depuis l'ESP32-P4 !",
            "LLM|<intent=pomodoro_start;min=3>|Pomodoro lancé : <MIN>.|fin",
            "MARQUEURS|<intent=pomodoro_start;min=3>|Pomodoro lancé : <MIN>.|Pomodoro lancé : 3 minutes.\r",
            "MARQUEURS|<intent=pomodoro_start;min=3>|Dans 3 minutes.|REFUS",
        ];

        MarkerLogChecker.Report report = MarkerLogChecker.Check(log);

        Assert.Equal(2, report.Checked);
        Assert.Empty(report.Differences);
    }

    [Fact]
    public void Check_ReportsADisagreement()
    {
        // La carte aurait oublié l'accord : « 1 minutes ».
        string[] log = ["MARQUEURS|<intent=pomodoro_start;min=1>|Top : <MIN>.|Top : 1 minutes."];

        MarkerLogChecker.Report report = MarkerLogChecker.Check(log);

        Assert.Single(report.Differences);
    }

    [Fact]
    public void Check_ReportsAMalformedLine()
    {
        Assert.Single(MarkerLogChecker.Check(["MARQUEURS|<intent=pomodoro_start;min=1>|Top."]).Differences);
    }
}
