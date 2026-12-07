using System.Text;
using LlmLab.DatasetGenerator.Agent;
using LlmLab.Inference;
using LlmLab.Tokenizer;

namespace LlmLab.Agent;

/// <summary>
/// Une session avec un vrai modèle : garde la liste des tokens du contexte, et ne fait
/// « lire » au modèle que ceux qu'il n'a pas encore lus.
/// </summary>
/// <remarks>
/// Le mécanisme tient en deux nombres : <c>_tokens.Count</c>, la longueur du texte, et
/// <c>_readCount</c>, le nombre de tokens déjà passés dans <see cref="ITransformer.Forward"/>
/// (donc présents dans le cache KV). Écrire du texte allonge la liste ; générer commence par
/// faire lire les tokens en retard, puis continue un token à la fois.
/// <para>
/// Rien n'est jamais recalculé : quand le résultat d'un outil arrive, le modèle a déjà lu la
/// demande et son propre appel. C'est l'équivalent d'une conversation qu'on reprend là où
/// on l'avait laissée.
/// </para>
/// </remarks>
public sealed class ModelSession : ITextSession
{
    private readonly ITransformer _transformer;
    private readonly BpeTokenizer _tokenizer;
    private readonly Sampler _sampler;
    private readonly ITokenConstraint? _constraint;
    private readonly int _resultTagId;

    // Le contexte : tous les tokens de l'échange, BOS compris.
    private readonly List<int> _tokens = [];

    // Combien de tokens du contexte le modèle a déjà lus (= positions présentes dans le cache KV).
    private int _readCount;

    // Les logits rendus par le dernier Forward : les scores du token qui SUIT le dernier token lu.
    private float[]? _logits;

    /// <summary>Prépare une session.</summary>
    /// <param name="transformer">Modèle chargé.</param>
    /// <param name="tokenizer">Tokenizer du même entraînement ; il doit contenir la balise <c>&lt;result&gt;</c>.</param>
    /// <param name="sampler">Stratégie de choix des tokens.</param>
    /// <param name="constraint">Contrainte appliquée aux logits avant chaque choix (étape 4), ou <c>null</c>.</param>
    /// <exception cref="ArgumentException">Le vocabulaire ne contient pas la balise <c>&lt;result&gt;</c>.</exception>
    public ModelSession(ITransformer transformer, BpeTokenizer tokenizer, Sampler sampler, ITokenConstraint? constraint = null)
    {
        _transformer = transformer;
        _tokenizer = tokenizer;
        _sampler = sampler;
        _constraint = constraint;

        _resultTagId = tokenizer.FindToken(AgentFormat.ResultTag);
        if (_resultTagId == -1)
        {
            throw new ArgumentException(
                $"Le vocabulaire ne contient pas la balise {AgentFormat.ResultTag} : ce tokenizer n'est pas celui du mode agent.",
                nameof(tokenizer));
        }
    }

    /// <summary>Nombre d'appels au modèle depuis le dernier <see cref="Start"/> : la mesure du coût d'un échange.</summary>
    public int ModelCalls { get; private set; }

    /// <summary>Les tokens du contexte, pour les tests et le diagnostic.</summary>
    public IReadOnlyList<int> Tokens => _tokens;

    /// <inheritdoc />
    public void Start(string request)
    {
        _tokens.Clear();
        _readCount = 0;
        _logits = null;
        ModelCalls = 0;

        // BOS, puis la demande. C'est le début d'un texte : l'espace factice est ajoutée,
        // exactement comme pour les entrées du module 2.
        _tokens.AddRange(_tokenizer.Encode(request, addBos: true, addEos: false));
        _constraint?.Reset(request);
    }

    /// <inheritdoc />
    public void Append(string text)
    {
        // Un MORCEAU à la suite d'une balise : pas d'espace factice devant.
        _tokens.AddRange(_tokenizer.Encode(text, addBos: false, addEos: false, addDummyPrefix: false));
    }

    /// <inheritdoc />
    public Generation Generate(int maxTokens)
    {
        ArgumentOutOfRangeException.ThrowIfNegativeOrZero(maxTokens);
        if (_tokens.Count == 0)
        {
            throw new InvalidOperationException("Appeler Start avant Generate.");
        }

        int seqLen = _transformer.Config.SeqLen;

        // 1. Rattraper le retard : faire lire au modèle les tokens écrits depuis la dernière fois
        //    (la demande au premier tour, le résultat d'un outil aux suivants).
        while (_readCount < _tokens.Count)
        {
            if (_readCount >= seqLen)
            {
                return new Generation(string.Empty, StopReason.ContextFull, 0);
            }

            _logits = _transformer.Forward(_tokens[_readCount], _readCount);
            _readCount++;
            ModelCalls++;
        }

        // 2. Le modèle écrit, un token à la fois.
        var bytes = new List<byte>();
        int written = 0;
        while (written < maxTokens)
        {
            // La contrainte met à « moins l'infini » les tokens interdits à cet endroit :
            // quel que soit le hasard, ils ne pourront pas être choisis.
            _constraint?.Apply(_logits!);
            int next = _sampler.Sample(_logits!);

            // BOS : le modèle estime que son texte est terminé. Il n'entre pas dans le contexte.
            if (next == BpeTokenizer.BosToken)
            {
                return new Generation(Encoding.UTF8.GetString([.. bytes]), StopReason.EndOfText, written);
            }

            int previous = _tokens[^1];   // [^1] : le dernier élément
            _tokens.Add(next);
            written++;
            _constraint?.Accept(next);

            // <result> : le modèle a fini son appel et passe la main. La balise est dans le
            // contexte ; elle sera lue au prochain Generate, avec le résultat qui la suivra.
            if (next == _resultTagId)
            {
                return new Generation(Encoding.UTF8.GetString([.. bytes]), StopReason.ResultTag, written);
            }

            bytes.AddRange(_tokenizer.DecodeToken(previous, next));

            if (_readCount >= seqLen)
            {
                return new Generation(Encoding.UTF8.GetString([.. bytes]), StopReason.ContextFull, written);
            }

            // Le token choisi est redonné au modèle : c'est la boucle autorégressive du module 1.
            _logits = _transformer.Forward(next, _readCount);
            _readCount++;
            ModelCalls++;
        }

        return new Generation(Encoding.UTF8.GetString([.. bytes]), StopReason.MaxTokens, written);
    }
}
