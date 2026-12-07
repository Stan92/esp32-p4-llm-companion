namespace LlmLab.Inference;

/// <summary>
/// La boucle de génération : enchaîne <see cref="Transformer.Forward"/> et
/// <see cref="Sampler.Sample"/> pour produire les tokens un par un
/// (étape 6 du module 1).
/// </summary>
/// <remarks>
/// <para>
/// Traduction de la boucle de la fonction <c>generate</c> de <c>run.c</c>. Cette classe
/// ne manipule que des identifiants de tokens : la conversion texte ↔ tokens est le
/// travail du tokenizer, fait par l'appelant (voir <c>LlmLab.Cli</c>).
/// </para>
/// <para>
/// Le principe s'appelle la génération <b>autorégressive</b> : le token que le modèle
/// vient de produire lui est redonné en entrée pour produire le suivant.
/// </para>
/// </remarks>
public sealed class TokenGenerator
{
    /// <summary>
    /// Token « début de séquence » (BOS) dans les vocabulaires de llama2.c. Pendant la
    /// génération, il sert aussi de signal de FIN : les histoires d'entraînement étaient
    /// séparées par ce token, donc le modèle le produit quand son histoire est finie.
    /// </summary>
    public const int BosToken = 1;

    private readonly ITransformer _transformer;
    private readonly Sampler _sampler;

    /// <summary>Associe un modèle et un échantillonneur.</summary>
    /// <exception cref="ArgumentException">Leurs tailles de vocabulaire diffèrent.</exception>
    public TokenGenerator(ITransformer transformer, Sampler sampler)
    {
        ArgumentNullException.ThrowIfNull(transformer);
        ArgumentNullException.ThrowIfNull(sampler);

        if (sampler.VocabSize != transformer.Config.VocabSize)
        {
            throw new ArgumentException(
                $"Le sampler attend {sampler.VocabSize} logits, le modèle en produit {transformer.Config.VocabSize}.",
                nameof(sampler));
        }

        _transformer = transformer;
        _sampler = sampler;
    }

    /// <summary>
    /// Génère une suite de tokens à partir d'un texte de départ.
    /// </summary>
    /// <remarks>
    /// <para>
    /// La suite renvoyée contient d'abord les tokens du texte de départ (sauf le
    /// premier, BOS), puis les tokens choisis par le modèle. Elle s'arrête quand le
    /// modèle produit BOS (fin de l'histoire) ou quand <paramref name="maxSteps"/> est atteint.
    /// </para>
    /// <para>
    /// Les tokens sont produits À LA DEMANDE (<c>yield return</c>) : le calcul du
    /// token n+1 ne démarre que lorsque l'appelant le réclame dans son
    /// <c>foreach</c>. On peut ainsi afficher le texte au fur et à mesure, et arrêter
    /// la génération en sortant simplement de la boucle.
    /// </para>
    /// </remarks>
    /// <param name="promptTokens">Tokens du texte de départ, BOS en premier (au moins un token).</param>
    /// <param name="maxSteps">
    /// Nombre maximal d'appels au modèle. 0, ou plus que la taille du contexte :
    /// on va jusqu'au bout du contexte (SeqLen), comme <c>run.c</c>.
    /// </param>
    /// <exception cref="ArgumentException">Le texte de départ est vide.</exception>
    /// <exception cref="ArgumentOutOfRangeException"><paramref name="maxSteps"/> est négatif.</exception>
    public IEnumerable<int> Generate(IReadOnlyList<int> promptTokens, int maxSteps = 0)
    {
        // Les contrôles sont ici, et la boucle dans une fonction locale : une méthode
        // qui contient « yield » ne commence à s'exécuter qu'au premier MoveNext().
        // Sans cette séparation, les exceptions ne seraient levées qu'au moment du
        // foreach, loin de l'appel fautif.
        ArgumentNullException.ThrowIfNull(promptTokens);
        ArgumentOutOfRangeException.ThrowIfNegative(maxSteps);

        if (promptTokens.Count == 0)
        {
            throw new ArgumentException("Il faut au moins un token de départ (BOS).", nameof(promptTokens));
        }

        int seqLen = _transformer.Config.SeqLen;
        int steps = maxSteps == 0 || maxSteps > seqLen ? seqLen : maxSteps;

        return Iterate(promptTokens, steps);
    }

    /// <summary>La boucle elle-même (voir <see cref="Generate"/>).</summary>
    private IEnumerable<int> Iterate(IReadOnlyList<int> promptTokens, int steps)
    {
        int token = promptTokens[0];   // le token donné au modèle à ce tour
        int position = 0;

        while (position < steps)
        {
            // 1. Le modèle note tous les tokens possibles pour la suite.
            float[] logits = _transformer.Forward(token, position);

            // 2. Décider du token suivant.
            int next;
            if (position < promptTokens.Count - 1)
            {
                // On est encore dans le texte de départ : la suite est imposée.
                // L'appel à Forward n'était pas inutile : il a rempli le cache KV,
                // c'est-à-dire fait « lire » ce token au modèle.
                next = promptTokens[position + 1];
            }
            else
            {
                // Le texte de départ est épuisé : le modèle choisit.
                next = _sampler.Sample(logits);
            }

            position++;

            // 3. BOS = le modèle estime que l'histoire est terminée.
            if (next == BosToken)
            {
                yield break;
            }

            // 4. Donner le token à l'appelant, puis le réinjecter en entrée au tour
            //    suivant : c'est la boucle autorégressive.
            yield return next;
            token = next;
        }
    }
}
