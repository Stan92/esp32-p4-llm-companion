using LlmLab.Tokenizer;

namespace LlmLab.Tests;

/// <summary>
/// Tests du chargement de tok512.bin (étape 3a).
/// Les valeurs attendues ont été lues directement dans le fichier tok512.bin.
/// </summary>
public class BpeTokenizerTests
{
    private const int VocabSize = 512;

    private static BpeTokenizer LoadTok512() => BpeTokenizer.Load(TestPaths.Tok512, VocabSize);

    [Fact]
    public void Load_ReadsHeaderAndVocabSize()
    {
        var tokenizer = LoadTok512();

        Assert.Equal(7, tokenizer.MaxTokenLength);
        Assert.Equal(VocabSize, tokenizer.VocabSize);
    }

    [Fact]
    public void Load_SpecialTokens()
    {
        var tokenizer = LoadTok512();

        Assert.Equal("<unk>", tokenizer.GetTokenText(BpeTokenizer.UnknownToken));

        // Piège : BOS et EOS sont entourés de retours à la ligne dans ce fichier.
        Assert.Equal("\n<s>\n", tokenizer.GetTokenText(BpeTokenizer.BosToken));
        Assert.Equal("\n</s>\n", tokenizer.GetTokenText(BpeTokenizer.EosToken));
    }

    [Theory]
    [InlineData(3, "<0x00>")]     // premier token-octet : octet 0x00 → id 0 + 3
    [InlineData(68, "<0x41>")]    // octet 0x41 ('A') → id 0x41 + 3 = 68
    [InlineData(258, "<0xFF>")]   // dernier token-octet : 0xFF + 3 = 258
    public void Load_ByteTokens(int id, string expectedText)
    {
        var tokenizer = LoadTok512();

        Assert.Equal(expectedText, tokenizer.GetTokenText(id));
    }

    [Theory]
    [InlineData(259, " t", 0f)]      // 1re fusion apprise : la paire la plus fréquente
    [InlineData(260, "he", -1f)]     // 2e fusion
    [InlineData(261, " a", -2f)]     // 3e fusion
    [InlineData(265, " the", -6f)]   // 7e fusion : construite à partir de " t" et "he"
    [InlineData(269, " and", -10f)]  // 11e fusion
    public void Load_LearnedTokens_TextAndScore(int id, string expectedText, float expectedScore)
    {
        var tokenizer = LoadTok512();

        Assert.Equal(expectedText, tokenizer.GetTokenText(id));
        Assert.Equal(expectedScore, tokenizer.GetTokenScore(id));
    }

    [Fact]
    public void FindToken_ReturnsIdOrMinusOne()
    {
        var tokenizer = LoadTok512();

        Assert.Equal(265, tokenizer.FindToken(" the"));
        Assert.Equal(-1, tokenizer.FindToken("th"));   // "th" n'existe pas dans tok512
    }

    [Fact]
    public void Load_TooLargeVocabSize_Throws()
    {
        // Le fichier ne contient que 512 tokens : en demander plus doit échouer proprement.
        Assert.Throws<InvalidDataException>(() => BpeTokenizer.Load(TestPaths.Tok512, VocabSize + 10));
    }

    // =====================================================================================
    // Étape 3b — Decode
    // =====================================================================================

    [Fact]
    public void DecodeToken_AfterBos_RemovesLeadingSpace()
    {
        var tokenizer = LoadTok512();

        // Token 403 = " Once"
        Assert.Equal("Once"u8.ToArray(), tokenizer.DecodeToken(BpeTokenizer.BosToken, 403));
        Assert.Equal(" Once"u8.ToArray(), tokenizer.DecodeToken(259, 403));   // pas après BOS : espace gardé
    }

    [Fact]
    public void DecodeToken_ByteToken_ReturnsTheByte()
    {
        var tokenizer = LoadTok512();

        Assert.Equal(new byte[] { 0x41 }, tokenizer.DecodeToken(-1, 68));   // "<0x41>" → 'A'
    }

    [Fact]
    public void Decode_ByteTokensOfOneCharacter_AreJoined()
    {
        var tokenizer = LoadTok512();

        // "日" n'est pas dans le vocabulaire : ses 3 octets UTF-8 (E6 97 A5) → ids 233, 154, 168
        Assert.Equal("日", tokenizer.Decode([233, 154, 168]));
    }

    // =====================================================================================
    // Étape 3c — Encode (résultats calculés avec l'algorithme de run.c sur tok512.bin)
    // =====================================================================================

    [Fact]
    public void Encode_OnceUponATime()
    {
        var tokenizer = LoadTok512();

        // BOS, " Once", " upon", " a", " time"
        Assert.Equal(new[] { 1, 403, 407, 261, 378 }, tokenizer.Encode("Once upon a time", addBos: true, addEos: false));
    }

    [Fact]
    public void Encode_WordSplitIntoSeveralTokens()
    {
        var tokenizer = LoadTok512();

        // "Hello" n'est pas un token entier : BOS, " He", "ll", "o", " w", "or", "ld", "!"
        Assert.Equal(new[] { 1, 346, 306, 414, 263, 304, 341, 443 },
                     tokenizer.Encode("Hello world!", addBos: true, addEos: false));
    }

    [Fact]
    public void Encode_UnknownCharacter_UsesByteTokens()
    {
        var tokenizer = LoadTok512();

        // BOS, " " (espace factice), puis les 3 octets de "日"
        Assert.Equal(new[] { 1, 410, 233, 154, 168 }, tokenizer.Encode("日", addBos: true, addEos: false));
    }

    [Fact]
    public void Encode_BosAndEos()
    {
        var tokenizer = LoadTok512();

        var tokens = tokenizer.Encode("Once", addBos: true, addEos: true);

        Assert.Equal(BpeTokenizer.BosToken, tokens[0]);
        Assert.Equal(BpeTokenizer.EosToken, tokens[^1]);   // ^1 = dernier élément
    }

    [Fact]
    public void Encode_EmptyText_OnlySpecialTokens()
    {
        var tokenizer = LoadTok512();

        Assert.Equal(new[] { 1 }, tokenizer.Encode("", addBos: true, addEos: false));
    }

    [Theory]
    [InlineData("Once upon a time")]
    [InlineData("Lily and Tom went to the park.")]
    [InlineData("Hello world!")]
    [InlineData("Un café à Paris, ça coûte 2€.")]   // accents et symboles
    [InlineData("日本語 😀")]                       // caractères absents du vocabulaire → tokens-octets
    public void EncodeThenDecode_ReturnsOriginalText(string text)
    {
        var tokenizer = LoadTok512();

        var tokens = tokenizer.Encode(text, addBos: true, addEos: true);

        Assert.Equal(text, tokenizer.Decode(tokens));
    }
}
