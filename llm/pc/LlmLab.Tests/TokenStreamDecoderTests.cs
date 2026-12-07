using LlmLab.Tokenizer;

namespace LlmLab.Tests;

/// <summary>Tests du décodage token par token (étape 6 du module 1).</summary>
public class TokenStreamDecoderTests
{
    private static BpeTokenizer LoadTok512() => BpeTokenizer.Load(TestPaths.Tok512, vocabSize: 512);

    [Fact]
    public void Append_AfterBos_RemovesLeadingSpace()
    {
        var decoder = new TokenStreamDecoder(LoadTok512());

        // BOS, " Once", " upon" → "Once" puis " upon".
        Assert.Equal("", decoder.Append(1));
        Assert.Equal("Once", decoder.Append(403));
        Assert.Equal(" upon", decoder.Append(407));
    }

    [Fact]
    public void Append_ByteTokens_WaitForTheCompleteCharacter()
    {
        // « é » = octets 0xC3 0xA9 → tokens-octets 0xC3 + 3 = 198 et 0xA9 + 3 = 172.
        var decoder = new TokenStreamDecoder(LoadTok512());

        Assert.Equal("", decoder.Append(198));    // premier octet : pas encore un caractère
        Assert.Equal("é", decoder.Append(172));   // second octet : le caractère est complet
    }

    [Theory]
    [InlineData("Once upon a time")]
    [InlineData("Un café à Paris, ça coûte 2€.")]
    [InlineData("日本語 😀")]
    public void Append_TokenByToken_GivesTheSameTextAsDecode(string text)
    {
        var tokenizer = LoadTok512();
        IReadOnlyList<int> tokens = tokenizer.Encode(text, addBos: true, addEos: true);
        var decoder = new TokenStreamDecoder(tokenizer);

        string streamed = string.Concat(tokens.Select(decoder.Append));

        Assert.Equal(tokenizer.Decode(tokens), streamed);
        Assert.Equal(text, streamed);
    }
}
