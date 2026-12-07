using System.Text;

namespace LlmLab.Tokenizer;

/// <summary>
/// Tokenizer BPE (Byte Pair Encoding) au format llama2.c (étape 3 du module 1).
/// </summary>
/// <remarks>
/// BPE en une phrase : le texte est d'abord découpé en caractères, puis les paires voisines
/// les plus utiles sont fusionnées en morceaux de plus en plus longs (les tokens).
///
/// Format du fichier <c>tok512.bin</c> (voir build_tokenizer() dans run.c) :
/// <code>
///   int max_token_length;            // longueur du plus long token, en octets
///   puis, pour chacun des vocab_size tokens :
///     float score;                   // priorité de fusion BPE (plus grand = fusionné en premier)
///     int   len;                     // longueur du texte du token, en octets
///     byte  text[len];               // texte du token en UTF-8 (sans zéro final)
/// </code>
/// Le nombre de tokens (vocab_size) n'est PAS dans le fichier : il vient de ModelConfig.VocabSize.
///
/// Tokens spéciaux : 0 = inconnu, 1 = BOS (début de séquence), 2 = EOS (fin).
/// Les tokens "&lt;0x00&gt;" à "&lt;0xFF&gt;" (ids 3 à 258) représentent des octets bruts.
/// </remarks>
public sealed class BpeTokenizer
{
    public const int UnknownToken = 0;
    public const int BosToken = 1;
    public const int EosToken = 2;

    /// <summary>Id du premier token-octet (&lt;0x00&gt;) : l'octet b a pour id b + ByteTokenOffset.</summary>
    public const int ByteTokenOffset = 3;

    // Id réel du token <0x00> dans CE vocabulaire. C'est 3 dans les vocabulaires de llama2.c,
    // mais des symboles réservés (les balises <call> et <result> du module 4) se placent juste
    // après les 3 tokens spéciaux et décalent les tokens-octets.
    private readonly int _byteTokenOffset;

    // Texte de chaque token, indexé par son id : _vocab[259] == " t".
    private readonly string[] _vocab;

    // Score de chaque token, indexé par son id : _scores[259] == 0, _scores[260] == -1.
    private readonly float[] _scores;

    // Dictionnaire inverse texte → id, pour retrouver vite un token pendant l'encodage (étape 3c).
    private readonly Dictionary<string, int> _idsByText;

    private BpeTokenizer(string[] vocab, float[] scores, int maxTokenLength)
    {
        _vocab = vocab;
        _scores = scores;
        MaxTokenLength = maxTokenLength;

        _idsByText = new Dictionary<string, int>(vocab.Length, StringComparer.Ordinal);
        for (int id = 0; id < vocab.Length; id++)
        {
            // TryAdd : si deux tokens avaient le même texte, on garde le premier (comme run.c,
            // qui garde le premier trouvé par sa recherche).
            _idsByText.TryAdd(vocab[id], id);
        }

        int firstByteToken = FindToken("<0x00>");
        _byteTokenOffset = firstByteToken == -1 ? ByteTokenOffset : firstByteToken;
    }

    /// <summary>Nombre de tokens du vocabulaire.</summary>
    public int VocabSize => _vocab.Length;

    /// <summary>Longueur du plus long token, en octets (7 pour tok512.bin).</summary>
    public int MaxTokenLength { get; }

    /// <summary>
    /// Charge le vocabulaire depuis un fichier tokenizer.bin au format llama2.c.
    /// </summary>
    /// <param name="path">Chemin du fichier (ex. tok512.bin).</param>
    /// <param name="vocabSize">Nombre de tokens, lu dans l'en-tête du modèle (ModelConfig.VocabSize).</param>
    /// <exception cref="ArgumentOutOfRangeException"><paramref name="vocabSize"/> n'est pas strictement positif.</exception>
    /// <exception cref="InvalidDataException">Le fichier est incohérent (longueur négative, fichier trop court…).</exception>
    public static BpeTokenizer Load(string path, int vocabSize)
    {
        ArgumentOutOfRangeException.ThrowIfNegativeOrZero(vocabSize);

        using var stream = File.OpenRead(path);
        using var reader = new BinaryReader(stream);

        // 1. En-tête : un seul entier.
        int maxTokenLength = reader.ReadInt32();

        var vocab = new string[vocabSize];
        var scores = new float[vocabSize];

        // 2. Un enregistrement par token : score, longueur, texte.
        int id = 0;
        try
        {
            for (; id < vocabSize; id++)
            {
                scores[id] = reader.ReadSingle();          // float 32 bits

                int length = reader.ReadInt32();
                if (length < 0 || length > maxTokenLength)
                {
                    throw new InvalidDataException(
                        $"Token {id} : longueur {length} invalide (max annoncé : {maxTokenLength}).");
                }

                byte[] bytes = reader.ReadBytes(length);
                if (bytes.Length != length)
                {
                    // ReadBytes ne lève pas d'exception en fin de fichier : il renvoie moins d'octets.
                    throw new EndOfStreamException();
                }

                // Le texte est stocké en UTF-8, sans zéro final.
                vocab[id] = Encoding.UTF8.GetString(bytes);
            }
        }
        catch (EndOfStreamException ex)
        {
            // ReadSingle / ReadInt32 lèvent EndOfStreamException si le fichier est trop court :
            // on la transforme en une erreur plus parlante.
            throw new InvalidDataException(
                $"Fin de fichier inattendue au token {id} : le fichier contient moins de {vocabSize} tokens.", ex);
        }

        return new BpeTokenizer(vocab, scores, maxTokenLength);
    }

    /// <summary>Texte brut d'un token, tel que stocké dans le fichier (ex. " the", "&lt;0x41&gt;").</summary>
    public string GetTokenText(int id) => _vocab[id];

    /// <summary>Score BPE d'un token : plus il est élevé (proche de 0), plus la fusion est prioritaire.</summary>
    public float GetTokenScore(int id) => _scores[id];

    /// <summary>Id d'un token à partir de son texte exact, ou -1 s'il n'existe pas.</summary>
    public int FindToken(string text) => _idsByText.TryGetValue(text, out int id) ? id : -1;

    // =====================================================================================
    // Étape 3b — Décodage : ids → texte
    // =====================================================================================

    /// <summary>
    /// Octets UTF-8 d'un token, en tenant compte du token précédent.
    /// </summary>
    /// <remarks>
    /// Traduction de la fonction <c>decode</c> de run.c. Deux subtilités :
    /// <list type="number">
    /// <item>juste après BOS, l'espace qui commence le token est retiré : c'est l'espace
    /// « factice » ajouté au début du texte par <see cref="Encode"/> ;</item>
    /// <item>un token-octet "&lt;0xXX&gt;" donne l'octet XX, et non le texte "&lt;0xXX&gt;".</item>
    /// </list>
    /// On renvoie des OCTETS et non une string : un caractère comme "日" est réparti sur trois
    /// tokens-octets, et un seul de ces octets n'est pas un caractère UTF-8 valide. Il faut
    /// recoller les octets de plusieurs tokens avant de les convertir en texte.
    /// </remarks>
    public byte[] DecodeToken(int previousToken, int token)
    {
        string piece = _vocab[token];

        // 1. Après BOS, on retire l'espace initial.
        if (previousToken == BosToken && piece.StartsWith(' '))
        {
            piece = piece[1..];   // ≈ piece.Substring(1)
        }

        // 2. Token-octet "<0xXX>" → l'octet XX.
        if (TryParseByteToken(piece, out byte value))
        {
            return [value];       // tableau d'un seul octet (syntaxe C# 12)
        }

        return Encoding.UTF8.GetBytes(piece);
    }

    /// <summary>
    /// Convertit une suite d'ids en texte.
    /// </summary>
    /// <remarks>
    /// Les tokens spéciaux BOS et EOS ne produisent pas de texte (ils servent seulement de repères).
    /// Pour afficher le texte AU FUR ET À MESURE de la génération (module 1, étape 6), on utilisera
    /// <c>Encoding.UTF8.GetDecoder()</c>, qui sait attendre les octets manquants d'un caractère.
    /// </remarks>
    public string Decode(IEnumerable<int> tokens)
    {
        ArgumentNullException.ThrowIfNull(tokens);

        var bytes = new List<byte>();
        int previous = -1;   // -1 : aucun token précédent

        foreach (int token in tokens)
        {
            if (token != BosToken && token != EosToken)
            {
                bytes.AddRange(DecodeToken(previous, token));
            }

            previous = token;
        }

        return Encoding.UTF8.GetString(bytes.ToArray());
    }

    /// <summary>
    /// Reconnaît un token-octet de la forme "&lt;0xXX&gt;" (exactement 6 caractères).
    /// </summary>
    private static bool TryParseByteToken(string piece, out byte value)
    {
        value = 0;
        return piece.Length == 6
            && piece.StartsWith("<0x", StringComparison.Ordinal)
            && piece[5] == '>'
            && byte.TryParse(piece.AsSpan(3, 2), System.Globalization.NumberStyles.HexNumber, null, out value);
    }

    // =====================================================================================
    // Étape 3c — Encodage : texte → ids
    // =====================================================================================

    /// <summary>
    /// Découpe un texte en tokens avec l'algorithme BPE.
    /// </summary>
    /// <param name="text">Le texte à découper.</param>
    /// <param name="addBos">Ajouter BOS (id 1) au début. Toujours vrai pour donner un texte au modèle.</param>
    /// <param name="addEos">Ajouter EOS (id 2) à la fin.</param>
    /// <param name="addDummyPrefix">
    /// Ajouter l'espace « factice » devant le texte (voir le point 2 ci-dessous). Vrai pour un texte
    /// complet. Faux pour un MORCEAU ajouté à la suite d'un texte déjà commencé (module 4 : le
    /// résultat d'un outil, écrit juste après une balise) : il ne commence pas une phrase.
    /// </param>
    /// <remarks>
    /// Traduction de la fonction <c>encode</c> de run.c. Principe : chaque caractère devient un
    /// token, puis on fusionne, tour après tour, la paire voisine dont la fusion a le meilleur
    /// score dans le vocabulaire, jusqu'à ce qu'aucune fusion ne soit possible.
    /// </remarks>
    public IReadOnlyList<int> Encode(string text, bool addBos, bool addEos, bool addDummyPrefix = true)
    {
        ArgumentNullException.ThrowIfNull(text);

        var tokens = new List<int>();

        // ---------------------------------------------------------------------------------
        // 1. BOS (optionnel)
        // ---------------------------------------------------------------------------------
        if (addBos)
        {
            tokens.Add(BosToken);
        }

        // ---------------------------------------------------------------------------------
        // 2. Espace « factice » en tête (convention SentencePiece)
        //    Les tokens du vocabulaire incluent l'espace qui précède un mot (" Once", " upon").
        //    En ajoutant un espace devant le texte, le premier mot pourra lui aussi devenir
        //    un token de la forme " Mot".
        // ---------------------------------------------------------------------------------
        if (text.Length > 0 && addDummyPrefix)
        {
            int spaceId = FindToken(" ");
            if (spaceId == -1)
            {
                throw new InvalidOperationException("Le vocabulaire ne contient pas le token \" \".");
            }

            tokens.Add(spaceId);
        }

        // ---------------------------------------------------------------------------------
        // 3. Un token par caractère
        //    Un "Rune" est un caractère Unicode complet (même "😀", qui occupe deux char en C#).
        //    Si le caractère n'est pas dans le vocabulaire, on le remplace par ses octets UTF-8,
        //    chacun devenant un token-octet : id = octet + 3.
        // ---------------------------------------------------------------------------------
        Span<byte> utf8 = stackalloc byte[4];   // un caractère UTF-8 fait au plus 4 octets

        foreach (Rune rune in text.EnumerateRunes())
        {
            int id = FindToken(rune.ToString());
            if (id != -1)
            {
                tokens.Add(id);
                continue;
            }

            int byteCount = rune.EncodeToUtf8(utf8);
            for (int i = 0; i < byteCount; i++)
            {
                tokens.Add(utf8[i] + _byteTokenOffset);
            }
        }

        // ---------------------------------------------------------------------------------
        // 4. Fusions BPE
        //    À chaque tour : parmi toutes les paires de tokens VOISINS dont la concaténation
        //    existe dans le vocabulaire, on fusionne celle qui a le MEILLEUR score.
        //    On s'arrête quand plus aucune paire ne peut fusionner.
        // ---------------------------------------------------------------------------------
        while (true)
        {
            float bestScore = float.NegativeInfinity;
            int bestId = -1;      // id du token résultant de la meilleure fusion
            int bestIndex = -1;   // position de la paire (tokens[bestIndex], tokens[bestIndex + 1])

            for (int i = 0; i < tokens.Count - 1; i++)
            {
                string merged = _vocab[tokens[i]] + _vocab[tokens[i + 1]];
                int id = FindToken(merged);

                // ">" strict : à score égal, la paire la plus à gauche l'emporte (comme run.c).
                if (id != -1 && _scores[id] > bestScore)
                {
                    bestScore = _scores[id];
                    bestId = id;
                    bestIndex = i;
                }
            }

            if (bestIndex == -1)
            {
                break;   // plus aucune fusion possible
            }

            // Remplacer la paire par le token fusionné.
            tokens[bestIndex] = bestId;
            tokens.RemoveAt(bestIndex + 1);
        }

        // ---------------------------------------------------------------------------------
        // 5. EOS (optionnel)
        // ---------------------------------------------------------------------------------
        if (addEos)
        {
            tokens.Add(EosToken);
        }

        return tokens;
    }
}
