using LlmLab.Agent;
using Xunit;

namespace LlmLab.Tests.Agent;

/// <summary>Tests de <see cref="WifiQrParser"/> : lecture du texte d'un code QR de partage Wi-Fi.</summary>
public class WifiQrParserTests
{
    [Fact]
    public void TryParse_CodeHabituel_RendLesTroisChamps()
    {
        bool ok = WifiQrParser.TryParse("WIFI:T:WPA;S:MaisonStan;P:motdepasse123;;", out var c, out string problem);

        Assert.True(ok, problem);
        Assert.Equal("MaisonStan", c!.Ssid);
        Assert.Equal("motdepasse123", c.Password);
        Assert.Equal(WifiSecurity.Password, c.Security);
        Assert.False(c.Hidden);
    }

    [Fact]
    public void TryParse_OrdreDifferentEtReseauCache_EstAccepte()
    {
        // Les champs peuvent venir dans n'importe quel ordre (iOS met S en premier).
        bool ok = WifiQrParser.TryParse("WIFI:S:Box 2.4;T:SAE;P:abcdefgh;H:true;;", out var c, out _);

        Assert.True(ok);
        Assert.Equal("Box 2.4", c!.Ssid);
        Assert.Equal("abcdefgh", c.Password);
        Assert.True(c.Hidden);
    }

    [Fact]
    public void TryParse_CaracteresEchappes_SontRendusTelsQuels()
    {
        // Dans le code : nom « a;b » et mot de passe « p:1\2,3"4 » (9 caractères).
        bool ok = WifiQrParser.TryParse("WIFI:T:WPA;S:a\\;b;P:p\\:1\\\\2\\,3\\\"4;;", out var c, out string problem);

        Assert.True(ok, problem);
        Assert.Equal("a;b", c!.Ssid);
        Assert.Equal("p:1\\2,3\"4", c.Password);
    }

    [Fact]
    public void TryParse_DeuxPointsNonEchappesDansLaValeur_SontGardes()
    {
        // Seul le PREMIER « : » sépare le nom du champ de sa valeur.
        bool ok = WifiQrParser.TryParse("WIFI:T:WPA;S:cafe;P:12:34:56:78;;", out var c, out _);

        Assert.True(ok);
        Assert.Equal("12:34:56:78", c!.Password);
    }

    [Theory]
    [InlineData("WIFI:T:nopass;S:Invites;;")]
    [InlineData("WIFI:S:Invites;;")]
    [InlineData("WIFI:T:;S:Invites;P:;;")]
    public void TryParse_ReseauOuvert_NAPasDeMotDePasse(string text)
    {
        bool ok = WifiQrParser.TryParse(text, out var c, out string problem);

        Assert.True(ok, problem);
        Assert.Equal(WifiSecurity.Open, c!.Security);
        Assert.Equal(string.Empty, c.Password);
    }

    [Fact]
    public void TryParse_SansPointVirguleFinal_EstTolere()
    {
        bool ok = WifiQrParser.TryParse("WIFI:T:WPA;S:cafe;P:abcdefgh", out var c, out _);

        Assert.True(ok);
        Assert.Equal("abcdefgh", c!.Password);
    }

    [Fact]
    public void TryParse_ChampInconnu_EstIgnore()
    {
        bool ok = WifiQrParser.TryParse("WIFI:T:WPA;X:quelquechose;S:cafe;P:abcdefgh;;", out var c, out _);

        Assert.True(ok);
        Assert.Equal("cafe", c!.Ssid);
    }

    [Theory]
    [InlineData("https://example.com", "WIFI:")]                              // pas un partage Wi-Fi
    [InlineData("wifi:T:WPA;S:cafe;P:abcdefgh;;", "WIFI:")]                   // préfixe en minuscules
    [InlineData("WIFI:T:WPA;P:abcdefgh;;", "nom de réseau absent")]
    [InlineData("WIFI:T:WPA;S:;P:abcdefgh;;", "nom de réseau absent")]
    [InlineData("WIFI:T:WPA;S:cafe;P:court;;", "trop court")]
    [InlineData("WIFI:T:WPA;S:cafe;;", "trop court")]                         // protégé mais sans mot de passe
    [InlineData("WIFI:T:WEP;S:cafe;P:abcdefgh;;", "WEP")]
    [InlineData("WIFI:T:WPA2-EAP;S:cafe;P:abcdefgh;;", "entreprise")]
    [InlineData("WIFI:T:TRUC;S:cafe;P:abcdefgh;;", "inconnu")]
    [InlineData("WIFI:T:WPA;S:cafe;S:autre;P:abcdefgh;;", "en double")]
    [InlineData("WIFI:T:WPA;S:cafe;P:abcdefgh\\", "barre oblique")]
    [InlineData("WIFI:T:WPA;S:cafe;sansdeuxpoints", "deux-points")]
    public void TryParse_CodeInvalide_EstRefuseAvecUneRaison(string text, string expectedInProblem)
    {
        bool ok = WifiQrParser.TryParse(text, out var c, out string problem);

        Assert.False(ok);
        Assert.Null(c);
        Assert.Contains(expectedInProblem, problem);
    }

    [Fact]
    public void TryParse_NomDeReseau_EstLimiteEnOctetsEtNonEnCaracteres()
    {
        // 32 lettres simples : accepté. 17 « é » = 34 octets en UTF-8 : refusé.
        Assert.True(WifiQrParser.TryParse("WIFI:T:nopass;S:" + new string('a', 32) + ";;", out _, out _));
        Assert.False(WifiQrParser.TryParse("WIFI:T:nopass;S:" + new string('é', 17) + ";;", out _, out string problem));
        Assert.Contains("trop long", problem);
    }

    [Fact]
    public void TryParse_MotDePasse_EstLimiteA64Octets()
    {
        Assert.True(WifiQrParser.TryParse("WIFI:T:WPA;S:cafe;P:" + new string('a', 64) + ";;", out _, out _));
        Assert.False(WifiQrParser.TryParse("WIFI:T:WPA;S:cafe;P:" + new string('a', 65) + ";;", out _, out string problem));
        Assert.Contains("trop long", problem);
    }

    [Fact]
    public void TryParse_LeMessageDErreur_NeContientJamaisLeMotDePasse()
    {
        // Règle de sécurité : la raison d'un refus peut finir dans un journal.
        WifiQrParser.TryParse("WIFI:T:WEP;S:cafe;P:SecretTresSecret;;", out _, out string problem);

        Assert.DoesNotContain("SecretTresSecret", problem);
    }

    [Fact]
    public void IsWifiQr_DistingueUnPartageWifiDUnAutreCode()
    {
        Assert.True(WifiQrParser.IsWifiQr("WIFI:S:cafe;;"));
        Assert.False(WifiQrParser.IsWifiQr("pomodoro"));
    }
}
