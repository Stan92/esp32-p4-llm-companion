using System.Runtime.InteropServices;

namespace LlmLab.Inference;

/// <summary>
/// Les poids du modèle : UN grand tableau de <see cref="float"/>, et la position de
/// chaque matrice à l'intérieur.
/// </summary>
/// <remarks>
/// <para>
/// Équivalent de la structure <c>TransformerWeights</c> et de la fonction
/// <c>memory_map_weights</c> de <c>run.c</c>. En C, chaque matrice est un pointeur
/// (<c>float* wq</c>) vers un endroit du fichier. En C#, on garde un seul
/// <c>float[]</c> et on retient, pour chaque matrice, l'indice où elle commence
/// (son « offset »). Chaque méthode renvoie ensuite une fenêtre
/// (<see cref="ReadOnlySpan{T}"/>) sur la bonne portion, sans rien copier.
/// </para>
/// <para>
/// Le fichier ne contient AUCUN séparateur ni nom : seul l'ORDRE permet de savoir
/// quelle matrice est où. Une erreur d'ordre ne provoque aucune exception, seulement
/// des résultats faux. C'est pour cela que le constructeur vérifie le nombre total
/// de poids, et que les tests vérifient chaque offset.
/// </para>
/// <para>
/// Les matrices « par couche » (wq, w1…) sont rangées couche après couche :
/// la matrice de la couche <c>l</c> commence à <c>offset + l × taille d'une matrice</c>.
/// C'est le <c>w->wq + l*dim*dim</c> de <c>run.c</c>.
/// </para>
/// </remarks>
public sealed class TransformerWeights
{
    /// <summary>Tous les poids, dans l'ordre du fichier (sans l'en-tête).</summary>
    private readonly float[] _data;

    // Dimensions recopiées de la configuration, pour alléger les calculs d'indices.
    private readonly int _dim;
    private readonly int _hiddenDim;
    private readonly int _kvDim;
    private readonly int _vocabSize;
    private readonly int _layerCount;

    // Indice de début de chaque groupe de poids dans _data.
    private readonly int _tokenEmbeddingOffset;
    private readonly int _rmsAttOffset;
    private readonly int _wqOffset;
    private readonly int _wkOffset;
    private readonly int _wvOffset;
    private readonly int _woOffset;
    private readonly int _rmsFfnOffset;
    private readonly int _w1Offset;
    private readonly int _w2Offset;
    private readonly int _w3Offset;
    private readonly int _rmsFinalOffset;
    private readonly int _wclsOffset;

    /// <summary>
    /// Découpe un tableau de poids selon la configuration du modèle.
    /// </summary>
    /// <param name="config">Configuration lue dans l'en-tête du fichier.</param>
    /// <param name="data">Tous les float qui suivent l'en-tête. Le tableau n'est pas copié.</param>
    /// <exception cref="InvalidDataException">
    /// Le nombre de poids ne correspond pas à <see cref="ModelConfig.ExpectedWeightCount"/>.
    /// </exception>
    public TransformerWeights(ModelConfig config, float[] data)
    {
        ArgumentNullException.ThrowIfNull(config);
        ArgumentNullException.ThrowIfNull(data);

        // Garde-fou : si la taille ne colle pas, la découpe ci-dessous serait fausse.
        long expected = config.ExpectedWeightCount();
        if (data.Length != expected)
        {
            throw new InvalidDataException(
                $"Nombre de poids incorrect : {data.Length:N0} lus, {expected:N0} attendus pour {config}.");
        }

        _data = data;
        _dim = config.Dim;
        _hiddenDim = config.HiddenDim;
        _kvDim = config.KvDim;
        _vocabSize = config.VocabSize;
        _layerCount = config.LayerCount;

        // On avance un « curseur » dans le tableau, exactement comme le pointeur ptr
        // de memory_map_weights : on note où commence un groupe, puis on saute sa taille.
        // L'ordre ci-dessous est celui du fichier et ne doit JAMAIS être changé.
        int offset = 0;

        _tokenEmbeddingOffset = offset;            // (vocab_size, dim)
        offset += _vocabSize * _dim;

        _rmsAttOffset = offset;                    // (couches, dim)
        offset += _layerCount * _dim;

        _wqOffset = offset;                        // (couches, dim lignes, dim colonnes)
        offset += _layerCount * _dim * _dim;

        _wkOffset = offset;                        // (couches, kv_dim lignes, dim colonnes)
        offset += _layerCount * _kvDim * _dim;

        _wvOffset = offset;                        // (couches, kv_dim lignes, dim colonnes)
        offset += _layerCount * _kvDim * _dim;

        _woOffset = offset;                        // (couches, dim lignes, dim colonnes)
        offset += _layerCount * _dim * _dim;

        _rmsFfnOffset = offset;                    // (couches, dim)
        offset += _layerCount * _dim;

        _w1Offset = offset;                        // (couches, hidden_dim lignes, dim colonnes)
        offset += _layerCount * _hiddenDim * _dim;

        _w2Offset = offset;                        // (couches, dim lignes, hidden_dim colonnes)
        offset += _layerCount * _dim * _hiddenDim;

        _w3Offset = offset;                        // (couches, hidden_dim lignes, dim colonnes)
        offset += _layerCount * _hiddenDim * _dim;

        _rmsFinalOffset = offset;                  // (dim)
        offset += _dim;

        // Deux anciennes tables de RoPE, encore présentes dans le fichier mais plus
        // utilisées : run.c recalcule les cos/sin à la volée. On les saute.
        offset += config.SeqLen * config.HeadSize / 2;   // freq_cis_real
        offset += config.SeqLen * config.HeadSize / 2;   // freq_cis_imag

        // Classifier : soit une matrice à part, tout à la fin du fichier,
        // soit (classifier partagé) la table des embeddings elle-même.
        _wclsOffset = config.SharedClassifier ? _tokenEmbeddingOffset : offset;
    }

    /// <summary>Nombre total de poids.</summary>
    public int Count => _data.Length;

    /// <summary>
    /// Lit tous les poids d'un fichier modèle (format « legacy » de llama2.c).
    /// </summary>
    /// <param name="path">Chemin du fichier <c>.bin</c>.</param>
    /// <param name="config">Configuration déjà lue dans l'en-tête du même fichier.</param>
    /// <exception cref="InvalidDataException">La taille du fichier ne correspond pas à la configuration.</exception>
    public static TransformerWeights Load(string path, ModelConfig config)
    {
        ArgumentNullException.ThrowIfNull(config);

        // Pour un petit modèle, le plus simple est de tout lire en mémoire d'un coup.
        // (run.c utilise mmap, qui laisse le système charger le fichier à la demande ;
        // l'équivalent .NET est MemoryMappedFile, utile pour un modèle de plusieurs Go.)
        byte[] bytes = File.ReadAllBytes(path);

        // Tout ce qui suit l'en-tête est une suite de float de 4 octets.
        ReadOnlySpan<byte> weightBytes = bytes.AsSpan(ModelConfig.HeaderSizeInBytes);
        if (weightBytes.Length % sizeof(float) != 0)
        {
            throw new InvalidDataException(
                $"Taille de fichier incorrecte : {bytes.Length:N0} octets (les poids ne font pas un nombre entier de float).");
        }

        // MemoryMarshal.Cast « regarde » les mêmes octets comme des float, sans conversion :
        // 4 octets consécutifs = 1 float. C'est le cast de pointeur du C :
        //   float* poids = (float*)octets;
        // Valable car le fichier est en little-endian, comme les processeurs x86/ARM
        // (et comme l'ESP32-P4).
        float[] data = MemoryMarshal.Cast<byte, float>(weightBytes).ToArray();

        return new TransformerWeights(config, data);
    }

    // -------------------------------------------------------------------------
    // Accès aux poids. Chaque méthode renvoie une fenêtre, sans copie.
    // -------------------------------------------------------------------------

    /// <summary>Vecteur d'embedding d'un token : la ligne <paramref name="token"/> de la table (dim nombres).</summary>
    public ReadOnlySpan<float> TokenEmbedding(int token)
    {
        if ((uint)token >= (uint)_vocabSize)
        {
            throw new ArgumentOutOfRangeException(nameof(token), token, $"Le token doit être entre 0 et {_vocabSize - 1}.");
        }

        return _data.AsSpan(_tokenEmbeddingOffset + token * _dim, _dim);
    }

    /// <summary>Gains de la RMSNorm placée avant l'attention (dim nombres).</summary>
    public ReadOnlySpan<float> RmsAttWeight(int layer) => PerLayer(_rmsAttOffset, layer, _dim);

    /// <summary>Matrice des requêtes Q : dim lignes × dim colonnes.</summary>
    public ReadOnlySpan<float> Wq(int layer) => PerLayer(_wqOffset, layer, _dim * _dim);

    /// <summary>Matrice des clés K : kv_dim lignes × dim colonnes.</summary>
    public ReadOnlySpan<float> Wk(int layer) => PerLayer(_wkOffset, layer, _kvDim * _dim);

    /// <summary>Matrice des valeurs V : kv_dim lignes × dim colonnes.</summary>
    public ReadOnlySpan<float> Wv(int layer) => PerLayer(_wvOffset, layer, _kvDim * _dim);

    /// <summary>Matrice de sortie de l'attention (recombine les têtes) : dim lignes × dim colonnes.</summary>
    public ReadOnlySpan<float> Wo(int layer) => PerLayer(_woOffset, layer, _dim * _dim);

    /// <summary>Gains de la RMSNorm placée avant le MLP (dim nombres).</summary>
    public ReadOnlySpan<float> RmsFfnWeight(int layer) => PerLayer(_rmsFfnOffset, layer, _dim);

    /// <summary>Première matrice du MLP (élargit) : hidden_dim lignes × dim colonnes.</summary>
    public ReadOnlySpan<float> W1(int layer) => PerLayer(_w1Offset, layer, _hiddenDim * _dim);

    /// <summary>Matrice de sortie du MLP (ramène à dim) : dim lignes × hidden_dim colonnes.</summary>
    public ReadOnlySpan<float> W2(int layer) => PerLayer(_w2Offset, layer, _dim * _hiddenDim);

    /// <summary>Matrice « porte » du MLP (SwiGLU) : hidden_dim lignes × dim colonnes.</summary>
    public ReadOnlySpan<float> W3(int layer) => PerLayer(_w3Offset, layer, _hiddenDim * _dim);

    /// <summary>Gains de la RMSNorm finale, après la dernière couche (dim nombres).</summary>
    public ReadOnlySpan<float> RmsFinalWeight => _data.AsSpan(_rmsFinalOffset, _dim);

    /// <summary>
    /// Classifier : vocab_size lignes × dim colonnes. Transforme le vecteur final en un
    /// score par token. Si le classifier est partagé, c'est la table des embeddings.
    /// </summary>
    public ReadOnlySpan<float> Wcls => _data.AsSpan(_wclsOffset, _vocabSize * _dim);

    /// <summary>
    /// Fenêtre sur la portion de la couche <paramref name="layer"/> dans un groupe de
    /// poids rangé couche après couche.
    /// </summary>
    private ReadOnlySpan<float> PerLayer(int groupOffset, int layer, int sizePerLayer)
    {
        // Le cast en uint teste « 0 <= layer < _layerCount » en une seule comparaison :
        // un nombre négatif devient un très grand nombre non signé.
        if ((uint)layer >= (uint)_layerCount)
        {
            throw new ArgumentOutOfRangeException(nameof(layer), layer, $"La couche doit être entre 0 et {_layerCount - 1}.");
        }

        return _data.AsSpan(groupOffset + layer * sizePerLayer, sizePerLayer);
    }
}
