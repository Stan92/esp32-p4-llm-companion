using System.Text;

namespace LlmLab.Tokenizer;

/// <summary>
/// Décode des tokens UN PAR UN, pour afficher le texte au fur et à mesure de la
/// génération (étape 6 du module 1).
/// </summary>
/// <remarks>
/// <para>
/// <see cref="BpeTokenizer.Decode"/> attend d'avoir tous les tokens. Pendant la
/// génération, on veut afficher chaque morceau dès qu'il arrive. Deux difficultés :
/// </para>
/// <list type="number">
/// <item>Le décodage d'un token dépend du précédent (l'espace retiré après BOS) :
/// il faut s'en souvenir d'un appel à l'autre.</item>
/// <item>Un caractère comme « é » peut arriver en DEUX tokens-octets. Le premier octet
/// seul n'est pas un caractère : il faut l'attendre. C'est le rôle du
/// <see cref="Decoder"/> de .NET, qui garde les octets incomplets en réserve.</item>
/// </list>
/// <para>
/// Différence avec <c>run.c</c> : sa fonction <c>safe_printf</c> envoie les octets tels
/// quels au terminal (et saute les octets de contrôle isolés). Ici, une suite d'octets
/// qui ne forme pas de l'UTF-8 valide est remplacée par le caractère « � ».
/// </para>
/// </remarks>
public sealed class TokenStreamDecoder
{
    private readonly BpeTokenizer _tokenizer;

    /// <summary>Convertisseur octets → caractères qui mémorise les octets en attente.</summary>
    private readonly Decoder _utf8Decoder = Encoding.UTF8.GetDecoder();

    /// <summary>Le token précédent (-1 : aucun).</summary>
    private int _previousToken = -1;

    /// <summary>Crée un décodeur pour un nouveau texte.</summary>
    public TokenStreamDecoder(BpeTokenizer tokenizer)
    {
        ArgumentNullException.ThrowIfNull(tokenizer);
        _tokenizer = tokenizer;
    }

    /// <summary>
    /// Ajoute un token et renvoie le texte qu'il permet d'afficher.
    /// </summary>
    /// <returns>
    /// Le nouveau morceau de texte. Chaîne vide pour BOS et EOS, ou si le token ne
    /// termine pas encore un caractère (octets UTF-8 en attente).
    /// </returns>
    public string Append(int token)
    {
        int previous = _previousToken;
        _previousToken = token;

        // BOS et EOS sont des repères, pas du texte (même règle que BpeTokenizer.Decode).
        if (token == BpeTokenizer.BosToken || token == BpeTokenizer.EosToken)
        {
            return string.Empty;
        }

        byte[] bytes = _tokenizer.DecodeToken(previous, token);

        // flush: false = « d'autres octets vont suivre, garde ce qui est incomplet ».
        char[] chars = new char[_utf8Decoder.GetCharCount(bytes, 0, bytes.Length, flush: false)];
        int charCount = _utf8Decoder.GetChars(bytes, 0, bytes.Length, chars, 0, flush: false);

        return new string(chars, 0, charCount);
    }
}
