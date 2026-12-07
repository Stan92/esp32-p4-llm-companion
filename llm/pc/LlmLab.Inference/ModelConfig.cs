namespace LlmLab.Inference;

/// <summary>
/// Configuration (les « hyperparamètres ») d'un modèle au format llama2.c.
/// </summary>
/// <remarks>
/// Le fichier .bin commence par un en-tête de 7 entiers 32 bits (little-endian),
/// dans cet ordre (voir la structure <c>Config</c> dans <c>run.c</c>) :
/// <code>
///   int dim;         // taille d'un vecteur d'embedding (largeur du modèle)
///   int hidden_dim;  // taille de la couche cachée du MLP (feed-forward)
///   int n_layers;    // nombre de couches (blocs transformer)
///   int n_heads;     // nombre de têtes d'attention pour les requêtes (Q)
///   int n_kv_heads;  // nombre de têtes pour les clés/valeurs (K, V) — peut être &lt; n_heads
///   int vocab_size;  // taille du vocabulaire ; NÉGATIF = poids de sortie non partagés
///   int seq_len;     // longueur maximale de séquence (contexte)
/// </code>
/// Juste après l'en-tête viennent les poids (des float 32 bits).
/// </remarks>
public sealed record ModelConfig(
    int Dim,
    int HiddenDim,
    int LayerCount,
    int HeadCount,
    int KvHeadCount,
    int VocabSize,
    int SeqLen,
    bool SharedClassifier)
{
    /// <summary>Taille de l'en-tête en octets : 7 entiers de 4 octets.</summary>
    public const int HeaderSizeInBytes = 7 * sizeof(int);

    /// <summary>Taille d'une tête d'attention : chaque tête traite une « tranche » de dim.</summary>
    public int HeadSize => Dim / HeadCount;

    /// <summary>Largeur des vecteurs K et V (plus petite que dim si KvHeadCount &lt; HeadCount).</summary>
    public int KvDim => KvHeadCount * HeadSize;

    /// <summary>
    /// Lit l'en-tête depuis un flux binaire positionné au début du fichier.
    /// </summary>
    public static ModelConfig ReadFrom(BinaryReader reader)
    {
        ArgumentNullException.ThrowIfNull(reader);

        // BinaryReader lit en little-endian, comme le format de llama2.c sur PC.
        int dim = reader.ReadInt32();
        int hiddenDim = reader.ReadInt32();
        int layerCount = reader.ReadInt32();
        int headCount = reader.ReadInt32();
        int kvHeadCount = reader.ReadInt32();
        int vocabSize = reader.ReadInt32();
        int seqLen = reader.ReadInt32();

        // Convention de llama2.c : un vocab_size négatif signale que la matrice de sortie
        // (le « classifier », wcls) est stockée à part, au lieu d'être partagée avec les embeddings.
        bool sharedClassifier = vocabSize > 0;
        vocabSize = Math.Abs(vocabSize);

        var config = new ModelConfig(dim, hiddenDim, layerCount, headCount, kvHeadCount,
                                     vocabSize, seqLen, sharedClassifier);
        config.Validate();
        return config;
    }

    /// <summary>Lit uniquement l'en-tête d'un fichier modèle.</summary>
    public static ModelConfig ReadFromFile(string path)
    {
        using var stream = File.OpenRead(path);
        using var reader = new BinaryReader(stream);
        return ReadFrom(reader);
    }

    /// <summary>Contrôles de cohérence : détecte un mauvais fichier ou un en-tête mal lu.</summary>
    private void Validate()
    {
        if (Dim <= 0 || HiddenDim <= 0 || LayerCount <= 0 || HeadCount <= 0 ||
            KvHeadCount <= 0 || VocabSize <= 0 || SeqLen <= 0)
        {
            throw new InvalidDataException($"En-tête invalide : {this}");
        }

        if (Dim % HeadCount != 0)
        {
            throw new InvalidDataException($"dim ({Dim}) doit être divisible par n_heads ({HeadCount}).");
        }

        if (HeadCount % KvHeadCount != 0)
        {
            throw new InvalidDataException(
                $"n_heads ({HeadCount}) doit être un multiple de n_kv_heads ({KvHeadCount}).");
        }
    }

    /// <summary>
    /// Calcule le nombre de valeurs <see cref="float"/> stockées après l'en-tête du fichier modèle.
    /// </summary>
    /// <remarks>
    /// <para>
    /// Les poids sont stockés à plat, sans séparateur, dans l'ordre de la fonction
    /// <c>memory_map_weights</c> de <c>run.c</c> (llama2.c). Connaître ce nombre permet de vérifier
    /// que l'on a bien compris la structure du modèle avant de découper les poids en matrices.
    /// </para>
    /// <para>
    /// Ordre des tenseurs : embeddings, RMSNorm attention, wq, wk, wv, wo, RMSNorm MLP,
    /// w1, w2, w3, RMSNorm finale, deux anciennes tables RoPE (ignorées),
    /// puis wcls uniquement si <see cref="SharedClassifier"/> vaut <see langword="false"/>.
    /// </para>
    /// <para>
    /// Le calcul est fait en <see cref="long"/> : pour les grands modèles, le nombre de poids
    /// dépasse la capacité d'un <see cref="int"/>.
    /// </para>
    /// </remarks>
    /// <returns>
    /// Le nombre total de poids. La taille attendue du fichier vaut
    /// <c>HeaderSizeInBytes + ExpectedWeightCount() * sizeof(float)</c>.
    /// </returns>
    /// <example>
    /// Pour <c>stories260K.bin</c> (dim 64, 5 couches, 8 têtes, 4 têtes KV, vocabulaire de 512) :
    /// <code>
    /// var config = ModelConfig.ReadFromFile("stories260K.bin");
    /// long poids = config.ExpectedWeightCount(); // 264 128
    /// </code>
    /// </example>
    public long ExpectedWeightCount()
    {
        long total = 0;

        // Table des embeddings : un vecteur de Dim nombres pour chacun des VocabSize tokens
        total += (long)VocabSize * Dim;          // 512 × 64 = 32 768

        // Poids de la RMSNorm avant l'attention : un vecteur de Dim nombres PAR COUCHE
        total += (long)LayerCount * Dim;         // 5 × 64 = 320

        // wq : projette le token en "requête" (ce que je cherche)          dim → n_heads*head_size
        total += (long)LayerCount * Dim * (HeadCount * HeadSize);

        // wk : projette le token en "clé"     (ce que je contiens)         dim → n_kv_heads*head_size
        total += (long)LayerCount * Dim * (KvHeadCount * HeadSize);

        // wv : projette le token en "valeur"  (ce que je transmets)        dim → n_kv_heads*head_size
        total += (long)LayerCount * Dim * (KvHeadCount * HeadSize);

        // wo : recombine la sortie des têtes                               n_heads*head_size → dim
        total += (long)LayerCount * (HeadCount * HeadSize) * Dim;

        // rms_ffn_weight : poids de la RMSNorm avant le MLP, un vecteur de Dim PAR COUCHE
        total += (long)LayerCount * Dim;

        // w1 : élargit le vecteur                                  dim → hidden_dim
        total += (long)LayerCount * Dim * HiddenDim;

        // w2 : ramène le vecteur à sa taille d'origine                  hidden_dim → dim
        total += (long)LayerCount * HiddenDim * Dim;

        // w3 : élargit le vecteur                                  dim → hidden_dim
        total += (long)LayerCount * Dim * HiddenDim;

        // rms_final_weight : RMSNorm finale, appliquée une seule fois après la dernière couche
        total += Dim;

        // freq_cis_real : ancienne table RoPE (partie réelle), ignorée
        total += (long)SeqLen * HeadSize / 2;
        // freq_cis_imag : ancienne table RoPE (partie imaginaire), ignorée
        total += (long)SeqLen * HeadSize / 2;

        if (!SharedClassifier)
        {
            // wcls : "classifier", transforme le vecteur final en un score par token   dim → vocab_size
            total += (long)VocabSize * Dim;
        }
        return total;
    }
}
