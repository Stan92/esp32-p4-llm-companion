namespace LlmLab.Inference;

/// <summary>
/// Le moteur int8 : même transformer que <see cref="Transformer"/>, mais avec des poids
/// quantifiés. Traduction de <c>runq.c</c> de llama2.c.
/// </summary>
/// <remarks>
/// <para>
/// Ce qui change par rapport au moteur float : les six grandes matrices de chaque couche
/// (et la table d'embeddings) sont en int8, et l'entrée de chaque multiplication est
/// quantifiée juste avant. Tout le reste est identique et reste en float : normalisations,
/// RoPE, attention, cache KV, softmax.
/// </para>
/// <para>
/// Format du fichier (« version 2 » de llama2.c) : un en-tête de 256 octets, les poids des
/// normalisations en float, puis chaque matrice sous la forme « entiers, puis échelles ».
/// </para>
/// </remarks>
public sealed class QuantizedTransformer : ITransformer
{
    /// <summary>Les 4 premiers octets d'un fichier int8 : « ak42 » lu comme un entier.</summary>
    public const uint Magic = 0x616b3432;

    /// <summary>Taille de l'en-tête d'un fichier int8, en octets.</summary>
    public const int HeaderSizeInBytes = 256;

    // ---- Poids -----------------------------------------------------------------------
    private readonly float[] _tokenEmbeddings;         // table d'embeddings, déquantifiée au chargement
    private readonly float[] _rmsAttWeights;           // (couches × dim), float
    private readonly float[] _rmsFfnWeights;           // (couches × dim), float
    private readonly float[] _rmsFinalWeight;          // (dim), float
    private readonly QuantizedTensor[] _wq, _wk, _wv, _wo, _w1, _w2, _w3;   // une matrice par couche
    private readonly QuantizedTensor _wcls;            // classifier (souvent la table d'embeddings)

    // ---- Tampons de calcul (mêmes noms que runq.c) -----------------------------------
    private readonly float[] _x, _xb, _xb2, _hb, _hb2, _q, _att, _logits;
    private readonly QuantizedTensor _xq;              // entrée quantifiée de taille dim
    private readonly QuantizedTensor _hq;              // entrée quantifiée de taille hidden_dim
    private readonly float[] _keyCache;
    private readonly float[] _valueCache;
    private int _cachedPositions;

    private QuantizedTransformer(
        ModelConfig config, int groupSize, float[] rmsAtt, float[] rmsFfn, float[] rmsFinal,
        QuantizedTensor tokens, QuantizedTensor[] wq, QuantizedTensor[] wk, QuantizedTensor[] wv,
        QuantizedTensor[] wo, QuantizedTensor[] w1, QuantizedTensor[] w2, QuantizedTensor[] w3,
        QuantizedTensor wcls)
    {
        Config = config;
        GroupSize = groupSize;
        _rmsAttWeights = rmsAtt;
        _rmsFfnWeights = rmsFfn;
        _rmsFinalWeight = rmsFinal;
        (_wq, _wk, _wv, _wo, _w1, _w2, _w3, _wcls) = (wq, wk, wv, wo, w1, w2, w3, wcls);

        // La table d'embeddings sert à RECOPIER une ligne dans x, pas à multiplier : on la
        // remet en float une fois pour toutes (comme runq.c). Sa version int8 reste utilisée
        // par le classifier quand il est partagé.
        _tokenEmbeddings = new float[config.VocabSize * config.Dim];
        QuantizedOps.Dequantize(_tokenEmbeddings, tokens, groupSize);

        _x = new float[config.Dim];
        _xb = new float[config.Dim];
        _xb2 = new float[config.Dim];
        _hb = new float[config.HiddenDim];
        _hb2 = new float[config.HiddenDim];
        _q = new float[config.Dim];
        _att = new float[config.HeadCount * config.SeqLen];
        _logits = new float[config.VocabSize];
        _xq = new QuantizedTensor(new sbyte[config.Dim], new float[config.Dim / groupSize]);
        _hq = new QuantizedTensor(new sbyte[config.HiddenDim], new float[config.HiddenDim / groupSize]);
        _keyCache = new float[config.LayerCount * config.SeqLen * config.KvDim];
        _valueCache = new float[config.LayerCount * config.SeqLen * config.KvDim];
    }

    /// <inheritdoc />
    public ModelConfig Config { get; }

    /// <summary>Nombre d'entiers qui partagent un même facteur d'échelle.</summary>
    public int GroupSize { get; }

    /// <summary>Indique si un fichier est au format int8 (il commence par le nombre magique).</summary>
    public static bool IsQuantizedFile(string path)
    {
        using var stream = File.OpenRead(path);
        using var reader = new BinaryReader(stream);
        return stream.Length >= sizeof(uint) && reader.ReadUInt32() == Magic;
    }

    /// <summary>Charge un modèle int8.</summary>
    /// <exception cref="InvalidDataException">Le fichier n'est pas un modèle int8 valide.</exception>
    public static QuantizedTransformer Load(string path)
    {
        using var stream = File.OpenRead(path);
        using var reader = new BinaryReader(stream);

        // ---- En-tête (256 octets) -----------------------------------------------------
        if (stream.Length < HeaderSizeInBytes || reader.ReadUInt32() != Magic)
        {
            throw new InvalidDataException("Ce fichier n'est pas un modèle int8 (nombre magique absent).");
        }

        int version = reader.ReadInt32();
        if (version != 2)
        {
            throw new InvalidDataException($"Version {version} non prise en charge (2 attendue).");
        }

        // Les 7 entiers habituels, puis un octet « classifier partagé » et la taille de groupe.
        // "with" crée une copie du record en changeant une propriété.
        ModelConfig config = ModelConfig.ReadFrom(reader);
        config = config with { SharedClassifier = reader.ReadByte() != 0 };
        int groupSize = reader.ReadInt32();

        if (groupSize <= 0 || config.Dim % groupSize != 0 || config.HiddenDim % groupSize != 0)
        {
            throw new InvalidDataException(
                $"Taille de groupe {groupSize} incompatible avec dim {config.Dim} et hidden_dim {config.HiddenDim} : " +
                "les deux doivent en être des multiples (exporter avec export_q8.py).");
        }

        stream.Position = HeaderSizeInBytes;   // le reste de l'en-tête est du remplissage

        // ---- Normalisations, en float ---------------------------------------------------
        int dim = config.Dim;
        int layers = config.LayerCount;
        float[] rmsAtt = ReadFloats(reader, layers * dim);
        float[] rmsFfn = ReadFloats(reader, layers * dim);
        float[] rmsFinal = ReadFloats(reader, dim);

        // ---- Matrices quantifiées, dans l'ordre de memory_map_weights() de runq.c -------
        QuantizedTensor tokens = ReadTensor(reader, config.VocabSize * dim, groupSize);
        QuantizedTensor[] wq = ReadTensors(reader, layers, dim * dim, groupSize);
        QuantizedTensor[] wk = ReadTensors(reader, layers, dim * config.KvDim, groupSize);
        QuantizedTensor[] wv = ReadTensors(reader, layers, dim * config.KvDim, groupSize);
        QuantizedTensor[] wo = ReadTensors(reader, layers, dim * dim, groupSize);
        QuantizedTensor[] w1 = ReadTensors(reader, layers, dim * config.HiddenDim, groupSize);
        QuantizedTensor[] w2 = ReadTensors(reader, layers, config.HiddenDim * dim, groupSize);
        QuantizedTensor[] w3 = ReadTensors(reader, layers, dim * config.HiddenDim, groupSize);
        QuantizedTensor wcls = config.SharedClassifier
            ? tokens
            : ReadTensor(reader, config.VocabSize * dim, groupSize);

        if (stream.Position != stream.Length)
        {
            throw new InvalidDataException(
                $"Taille de fichier inattendue : {stream.Length} octets, {stream.Position} lus.");
        }

        return new QuantizedTransformer(config, groupSize, rmsAtt, rmsFfn, rmsFinal,
                                        tokens, wq, wk, wv, wo, w1, w2, w3, wcls);
    }

    /// <inheritdoc />
    public float[] Forward(int token, int position)
    {
        int dim = Config.Dim;
        int hiddenDim = Config.HiddenDim;
        int headSize = Config.HeadSize;
        int kvDim = Config.KvDim;
        int seqLen = Config.SeqLen;
        int kvMul = Config.HeadCount / Config.KvHeadCount;
        int gs = GroupSize;

        if ((uint)token >= (uint)Config.VocabSize)
        {
            throw new ArgumentOutOfRangeException(nameof(token), token, "Token hors du vocabulaire.");
        }

        if ((uint)position >= (uint)seqLen || position > _cachedPositions)
        {
            throw new ArgumentOutOfRangeException(nameof(position), position,
                $"Position invalide : entre 0 et {seqLen - 1}, et dans l'ordre (prochaine attendue : {_cachedPositions}).");
        }

        Span<float> x = _x;

        // 1. Embedding (table déjà remise en float).
        _tokenEmbeddings.AsSpan(token * dim, dim).CopyTo(x);

        for (int layer = 0; layer < Config.LayerCount; layer++)
        {
            // ---- Attention ------------------------------------------------------------
            MathOps.RmsNorm(_xb, x, _rmsAttWeights.AsSpan(layer * dim, dim));

            int layerOffset = layer * seqLen * kvDim;
            Span<float> k = _keyCache.AsSpan(layerOffset + position * kvDim, kvDim);
            Span<float> v = _valueCache.AsSpan(layerOffset + position * kvDim, kvDim);

            // Quantifier xb UNE fois, puis s'en servir pour les trois multiplications.
            QuantizedOps.Quantize(_xq, _xb, dim, gs);
            QuantizedOps.MatMul(_q, _xq, _wq[layer], dim, dim, gs);
            QuantizedOps.MatMul(k, _xq, _wk[layer], dim, kvDim, gs);
            QuantizedOps.MatMul(v, _xq, _wv[layer], dim, kvDim, gs);

            MathOps.Rope(_q, position, headSize);
            MathOps.Rope(k, position, headSize);

            // L'attention elle-même reste en float : identique au moteur float.
            for (int head = 0; head < Config.HeadCount; head++)
            {
                ReadOnlySpan<float> q = _q.AsSpan(head * headSize, headSize);
                Span<float> att = _att.AsSpan(head * seqLen, position + 1);
                int kvHeadOffset = (head / kvMul) * headSize;

                for (int t = 0; t <= position; t++)
                {
                    ReadOnlySpan<float> keyAtT = _keyCache.AsSpan(layerOffset + t * kvDim + kvHeadOffset, headSize);
                    float score = 0.0f;
                    for (int i = 0; i < headSize; i++)
                    {
                        score += q[i] * keyAtT[i];
                    }

                    att[t] = score / MathF.Sqrt(headSize);
                }

                MathOps.Softmax(att);

                Span<float> headOutput = _xb.AsSpan(head * headSize, headSize);
                headOutput.Clear();
                for (int t = 0; t <= position; t++)
                {
                    ReadOnlySpan<float> valueAtT = _valueCache.AsSpan(layerOffset + t * kvDim + kvHeadOffset, headSize);
                    float weight = att[t];
                    for (int i = 0; i < headSize; i++)
                    {
                        headOutput[i] += weight * valueAtT[i];
                    }
                }
            }

            QuantizedOps.Quantize(_xq, _xb, dim, gs);
            QuantizedOps.MatMul(_xb2, _xq, _wo[layer], dim, dim, gs);
            for (int i = 0; i < dim; i++)
            {
                x[i] += _xb2[i];
            }

            // ---- MLP ---------------------------------------------------------------------
            MathOps.RmsNorm(_xb, x, _rmsFfnWeights.AsSpan(layer * dim, dim));

            QuantizedOps.Quantize(_xq, _xb, dim, gs);
            QuantizedOps.MatMul(_hb, _xq, _w1[layer], dim, hiddenDim, gs);
            QuantizedOps.MatMul(_hb2, _xq, _w3[layer], dim, hiddenDim, gs);
            MathOps.SwiGlu(_hb, _hb2);

            QuantizedOps.Quantize(_hq, _hb, hiddenDim, gs);
            QuantizedOps.MatMul(_xb, _hq, _w2[layer], hiddenDim, dim, gs);
            for (int i = 0; i < dim; i++)
            {
                x[i] += _xb[i];
            }
        }

        // 3. Normalisation finale et classifier.
        MathOps.RmsNorm(x, x, _rmsFinalWeight);
        QuantizedOps.Quantize(_xq, x, dim, gs);
        QuantizedOps.MatMul(_logits, _xq, _wcls, dim, Config.VocabSize, gs);

        _cachedPositions = position + 1;
        return _logits;
    }

    private static float[] ReadFloats(BinaryReader reader, int count)
    {
        var values = new float[count];
        for (int i = 0; i < count; i++)
        {
            values[i] = reader.ReadSingle();
        }

        return values;
    }

    /// <summary>Lit une matrice : <paramref name="size"/> entiers, puis une échelle par groupe.</summary>
    private static QuantizedTensor ReadTensor(BinaryReader reader, int size, int groupSize)
    {
        byte[] bytes = reader.ReadBytes(size);
        if (bytes.Length != size)
        {
            throw new InvalidDataException("Fin de fichier inattendue dans une matrice quantifiée.");
        }

        // Les octets du fichier sont des entiers SIGNÉS : 0xFF vaut -1, pas 255.
        // Buffer.BlockCopy recopie les octets tels quels dans un tableau de sbyte.
        var values = new sbyte[size];
        Buffer.BlockCopy(bytes, 0, values, 0, size);

        return new QuantizedTensor(values, ReadFloats(reader, size / groupSize));
    }

    private static QuantizedTensor[] ReadTensors(BinaryReader reader, int count, int sizeEach, int groupSize)
    {
        var tensors = new QuantizedTensor[count];
        for (int i = 0; i < count; i++)
        {
            tensors[i] = ReadTensor(reader, sizeEach, groupSize);
        }

        return tensors;
    }
}
