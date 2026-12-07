namespace LlmLab.Inference;

/// <summary>
/// Le modèle transformer : configuration + poids + état de calcul + forward pass.
/// </summary>
/// <remarks>
/// <para>
/// Traduction de <c>reference/llama2.c/run.c</c> : la structure <c>Transformer</c>,
/// <c>malloc_run_state</c> (le constructeur) et <c>forward</c> (<see cref="Forward"/>).
/// Les noms des tampons (<c>x</c>, <c>xb</c>, <c>hb</c>…) sont ceux de <c>run.c</c>
/// pour que tu puisses lire les deux fichiers côte à côte.
/// </para>
/// <para>
/// Trois sortes de données, à ne pas confondre :
/// </para>
/// <list type="bullet">
/// <item><b>La configuration</b> (<see cref="Config"/>) : 7 entiers, les dimensions.</item>
/// <item><b>Les poids</b> (<see cref="TransformerWeights"/>) : ce que le modèle a appris.
/// Lus dans le fichier, jamais modifiés.</item>
/// <item><b>L'état de calcul</b> (les tampons ci-dessous, <c>RunState</c> dans run.c) :
/// de la mémoire de travail, réécrite à chaque appel de <see cref="Forward"/>.
/// On l'alloue UNE fois, au chargement : aucune allocation pendant la génération
/// (indispensable sur l'ESP32, et plus rapide sur PC).</item>
/// </list>
/// <para>
/// Un objet <see cref="Transformer"/> n'est pas utilisable par plusieurs threads à la
/// fois : ils se partageraient les tampons.
/// </para>
/// </remarks>
public sealed class Transformer : ITransformer
{
    private readonly TransformerWeights _weights;

    // ---- État de calcul : le vecteur qui traverse le modèle -------------------

    /// <summary>Le vecteur du token en cours, enrichi couche après couche (dim).</summary>
    private readonly float[] _x;

    /// <summary>Tampon de travail à l'intérieur d'un bloc, « x branch » (dim).</summary>
    private readonly float[] _xb;

    /// <summary>Second tampon de travail (dim).</summary>
    private readonly float[] _xb2;

    /// <summary>Vecteur élargi du MLP, sortie de w1 (hidden_dim).</summary>
    private readonly float[] _hb;

    /// <summary>Vecteur élargi du MLP, sortie de w3 (hidden_dim).</summary>
    private readonly float[] _hb2;

    /// <summary>La requête Q du token en cours (dim).</summary>
    private readonly float[] _q;

    /// <summary>Scores puis poids d'attention : une rangée de seq_len par tête (n_heads × seq_len).</summary>
    private readonly float[] _att;

    /// <summary>Résultat : un score par token du vocabulaire (vocab_size).</summary>
    private readonly float[] _logits;

    // ---- Le cache KV : la mémoire des tokens déjà vus -------------------------

    /// <summary>Clés K de tous les tokens déjà traités : (couches × seq_len × kv_dim).</summary>
    private readonly float[] _keyCache;

    /// <summary>Valeurs V de tous les tokens déjà traités : (couches × seq_len × kv_dim).</summary>
    private readonly float[] _valueCache;

    /// <summary>
    /// Nombre de positions dont le cache KV est rempli. Sert uniquement de garde-fou
    /// (absent de run.c) : voir le contrôle au début de <see cref="Forward"/>.
    /// </summary>
    private int _cachedPositions;

    /// <summary>
    /// Construit un modèle à partir de poids déjà chargés et alloue l'état de calcul.
    /// </summary>
    /// <param name="config">Configuration du modèle.</param>
    /// <param name="weights">Poids découpés selon cette même configuration.</param>
    /// <param name="matMulKind">Version du produit matrice × vecteur à utiliser (étape 7).</param>
    public Transformer(ModelConfig config, TransformerWeights weights, MatMulKind matMulKind = MatMulKind.Scalar)
    {
        ArgumentNullException.ThrowIfNull(config);
        ArgumentNullException.ThrowIfNull(weights);

        if (!Enum.IsDefined(matMulKind))
        {
            throw new ArgumentOutOfRangeException(nameof(matMulKind), matMulKind, "Version de MatMul inconnue.");
        }

        Config = config;
        MatMulKind = matMulKind;
        _weights = weights;

        // Équivalent de malloc_run_state. « new float[n] » met tout à zéro,
        // comme calloc en C.
        _x = new float[config.Dim];
        _xb = new float[config.Dim];
        _xb2 = new float[config.Dim];
        _hb = new float[config.HiddenDim];
        _hb2 = new float[config.HiddenDim];
        _q = new float[config.Dim];
        _att = new float[config.HeadCount * config.SeqLen];
        _logits = new float[config.VocabSize];

        // Le cache KV est de loin le plus gros tampon :
        // stories260K : 5 couches × 512 positions × 32 = 81 920 float par cache.
        // C'est LUI qui limitera la longueur du contexte sur l'ESP32.
        _keyCache = new float[config.LayerCount * config.SeqLen * config.KvDim];
        _valueCache = new float[config.LayerCount * config.SeqLen * config.KvDim];
    }

    /// <summary>Configuration du modèle (dimensions lues dans l'en-tête).</summary>
    public ModelConfig Config { get; }

    /// <summary>
    /// Version du produit matrice × vecteur utilisée par <see cref="Forward"/>.
    /// <see cref="MatMulKind.Scalar"/> (par défaut) reproduit <c>run.c</c> au bit près ;
    /// <see cref="MatMulKind.Simd"/> est plus rapide, avec des résultats qui peuvent
    /// différer au dernier chiffre.
    /// </summary>
    public MatMulKind MatMulKind { get; }

    /// <summary>Charge un modèle complet (en-tête + poids) depuis un fichier <c>.bin</c>.</summary>
    /// <param name="path">Chemin du fichier modèle au format « legacy » de llama2.c.</param>
    /// <param name="matMulKind">Version du produit matrice × vecteur à utiliser (étape 7).</param>
    /// <exception cref="InvalidDataException">En-tête invalide ou taille de fichier incohérente.</exception>
    public static Transformer Load(string path, MatMulKind matMulKind = MatMulKind.Scalar)
    {
        var config = ModelConfig.ReadFromFile(path);
        var weights = TransformerWeights.Load(path, config);
        return new Transformer(config, weights, matMulKind);
    }

    /// <summary>
    /// Aiguille vers la version de MatMul choisie à la construction. Tous les produits
    /// matrice × vecteur de <see cref="Forward"/> passent par ici : changer de version
    /// ne demande donc aucune autre modification du forward pass.
    /// </summary>
    private void MatMul(Span<float> output, ReadOnlySpan<float> x, ReadOnlySpan<float> w, int n, int d)
    {
        if (MatMulKind == MatMulKind.Simd)
        {
            MathOps.MatMulSimd(output, x, w, n, d);
        }
        else
        {
            MathOps.MatMul(output, x, w, n, d);
        }
    }

    /// <summary>
    /// Le « forward pass » : fait traverser le modèle à UN token et calcule les logits,
    /// c'est-à-dire un score pour chaque token du vocabulaire comme candidat à la suite.
    /// </summary>
    /// <remarks>
    /// <para>
    /// Le modèle ne reçoit qu'un token à la fois, mais il « voit » les précédents grâce
    /// au cache KV. Il faut donc appeler <c>Forward</c> pour les positions 0, 1, 2… dans
    /// l'ordre. Rappeler la position 0 démarre un nouveau texte.
    /// </para>
    /// <para>
    /// Le tableau renvoyé est un tampon interne, réutilisé : son contenu est écrasé au
    /// prochain appel (comme dans <c>run.c</c>). Copie-le si tu dois le garder.
    /// </para>
    /// </remarks>
    /// <param name="token">Identifiant du token d'entrée (0 à VocabSize − 1).</param>
    /// <param name="position">Position du token dans le texte (0 = premier, maximum SeqLen − 1).</param>
    /// <returns>Un tableau de VocabSize logits.</returns>
    /// <exception cref="ArgumentOutOfRangeException">Token ou position hors limites, ou position qui saute des tokens.</exception>
    public float[] Forward(int token, int position)
    {
        // Raccourcis, comme les « convenience variables » au début de forward() dans run.c.
        int dim = Config.Dim;
        int hiddenDim = Config.HiddenDim;
        int headSize = Config.HeadSize;
        int kvDim = Config.KvDim;
        int seqLen = Config.SeqLen;

        // Combien de têtes de requête partagent une même tête clé/valeur (GQA).
        // stories260K : 8 têtes Q / 4 têtes KV = 2.
        int kvMul = Config.HeadCount / Config.KvHeadCount;

        // ---- Contrôles (run.c n'en fait aucun : en C, une erreur ici lirait
        //      silencieusement de la mémoire au hasard) ---------------------------
        if ((uint)position >= (uint)seqLen)
        {
            throw new ArgumentOutOfRangeException(nameof(position), position,
                $"La position doit être entre 0 et {seqLen - 1} (taille du contexte).");
        }

        if (position > _cachedPositions)
        {
            // L'attention relirait dans le cache des positions jamais calculées.
            throw new ArgumentOutOfRangeException(nameof(position), position,
                $"Les positions doivent être calculées dans l'ordre : la prochaine attendue est {_cachedPositions}.");
        }

        Span<float> x = _x;

        // =====================================================================
        // 1. Embedding : le token devient un vecteur.
        //    On recopie la ligne « token » de la table (TokenEmbedding vérifie
        //    que le token existe). Recopier est obligatoire : x va être modifié,
        //    et il ne faut pas abîmer les poids.
        // =====================================================================
        _weights.TokenEmbedding(token).CopyTo(x);

        // =====================================================================
        // 2. Les couches. Chacune fait : x += attention(x), puis x += mlp(x).
        // =====================================================================
        for (int layer = 0; layer < Config.LayerCount; layer++)
        {
            // -----------------------------------------------------------------
            // 2a. ATTENTION : aller chercher des informations dans les tokens précédents.
            // -----------------------------------------------------------------

            // Normaliser x avant le bloc. Le résultat va dans xb : x reste intact,
            // on en aura besoin pour l'addition finale (connexion résiduelle).
            MathOps.RmsNorm(_xb, x, _weights.RmsAttWeight(layer));

            // Emplacement de CE token dans le cache KV de CETTE couche.
            // Le cache est un tableau à 3 dimensions rangé à plat :
            //   [couche][position][kv_dim]  →  indice = couche*seqLen*kvDim + position*kvDim
            int layerOffset = layer * seqLen * kvDim;
            Span<float> k = _keyCache.AsSpan(layerOffset + position * kvDim, kvDim);
            Span<float> v = _valueCache.AsSpan(layerOffset + position * kvDim, kvDim);

            // Fabriquer les trois vecteurs du token :
            //   Q « ce que je cherche », K « ce que je contiens », V « ce que je transmets ».
            // K et V sont écrits DIRECTEMENT dans le cache : ils y resteront pour
            // les tokens suivants, qui n'auront pas à les recalculer.
            MatMul(_q, _xb, _weights.Wq(layer), n: dim, d: dim);
            MatMul(k, _xb, _weights.Wk(layer), n: dim, d: kvDim);
            MatMul(v, _xb, _weights.Wv(layer), n: dim, d: kvDim);

            // RoPE : tourner Q et K selon la position, pour que l'attention tienne
            // compte de la distance entre tokens. V ne tourne pas.
            MathOps.Rope(_q, position, headSize);
            MathOps.Rope(k, position, headSize);

            // Attention multi-têtes : chaque tête travaille sur sa tranche de headSize
            // nombres, indépendamment des autres.
            for (int head = 0; head < Config.HeadCount; head++)
            {
                // La tranche de Q qui appartient à cette tête.
                ReadOnlySpan<float> q = _q.AsSpan(head * headSize, headSize);

                // Les scores de cette tête : un par token visible (positions 0 à position).
                Span<float> att = _att.AsSpan(head * seqLen, position + 1);

                // GQA : les têtes Q n° 0 et 1 lisent la tête KV n° 0, les 2 et 3 la n° 1…
                // La division entière fait ce regroupement.
                int kvHeadOffset = (head / kvMul) * headSize;

                // Comparer ma requête à la clé de CHAQUE token déjà vu, moi compris.
                for (int t = 0; t <= position; t++)
                {
                    ReadOnlySpan<float> keyAtT = _keyCache.AsSpan(layerOffset + t * kvDim + kvHeadOffset, headSize);

                    // Produit scalaire Q·K : score élevé = « ce token contient ce que je cherche ».
                    float score = 0.0f;
                    for (int i = 0; i < headSize; i++)
                    {
                        score += q[i] * keyAtT[i];
                    }

                    // Diviser par √headSize : sans cela, plus les têtes sont larges,
                    // plus les scores sont grands, et la softmax devient trop tranchée.
                    att[t] = score / MathF.Sqrt(headSize);
                }

                // Scores → pourcentages d'attention (somme = 1).
                MathOps.Softmax(att);

                // Moyenne pondérée des valeurs V : on récupère surtout l'information
                // des tokens les plus pertinents. Le résultat de la tête va dans sa
                // tranche de xb (dont l'ancien contenu n'est plus utile).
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

            // Recombiner les résultats des têtes (mis bout à bout dans xb) avec wo.
            MatMul(_xb2, _xb, _weights.Wo(layer), n: dim, d: dim);

            // Connexion résiduelle : on AJOUTE le résultat à x au lieu de le remplacer.
            for (int i = 0; i < dim; i++)
            {
                x[i] += _xb2[i];
            }

            // -----------------------------------------------------------------
            // 2b. MLP : transformer ce qui vient d'être récupéré.
            //     En PyTorch : w2( silu(w1(x)) * w3(x) )
            // -----------------------------------------------------------------

            MathOps.RmsNorm(_xb, x, _weights.RmsFfnWeight(layer));

            // Élargir le vecteur (dim → hidden_dim) par deux matrices en parallèle.
            MatMul(_hb, _xb, _weights.W1(layer), n: dim, d: hiddenDim);
            MatMul(_hb2, _xb, _weights.W3(layer), n: dim, d: hiddenDim);

            // Non-linéarité : hb = silu(hb) × hb2.
            MathOps.SwiGlu(_hb, _hb2);

            // Ramener à la taille d'origine (hidden_dim → dim).
            MatMul(_xb, _hb, _weights.W2(layer), n: hiddenDim, d: dim);

            // Seconde connexion résiduelle.
            for (int i = 0; i < dim; i++)
            {
                x[i] += _xb[i];
            }
        }

        // =====================================================================
        // 3. Sortie : une dernière normalisation (en place), puis le classifier
        //    transforme le vecteur (dim) en un score par token (vocab_size).
        // =====================================================================
        MathOps.RmsNorm(x, x, _weights.RmsFinalWeight);
        MatMul(_logits, x, _weights.Wcls, n: dim, d: Config.VocabSize);

        // Le cache est maintenant valide jusqu'à cette position incluse.
        // (Revenir en arrière, par exemple à 0, invalide ce qui suivait.)
        _cachedPositions = position + 1;

        return _logits;
    }
}
