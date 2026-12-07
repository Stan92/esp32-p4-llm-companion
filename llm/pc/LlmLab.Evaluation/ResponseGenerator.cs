using LlmLab.Inference;
using LlmLab.Tokenizer;

namespace LlmLab.Evaluation;

/// <summary>Une réponse produite pour une entrée.</summary>
/// <param name="Text">La phrase, sans l'entrée.</param>
/// <param name="Finished"><c>true</c> si la génération s'est arrêtée d'elle-même (token BOS).</param>
/// <param name="GeneratedTokens">Nombre de tokens écrits par le modèle (entrée non comptée).</param>
public sealed record GeneratedResponse(string Text, bool Finished, int GeneratedTokens);

/// <summary>
/// Quelque chose qui répond à une entrée structurée.
/// </summary>
/// <remarks>
/// L'interface sépare « produire une réponse » de « l'évaluer ». Le banc fonctionne ainsi avec
/// un vrai modèle, et les tests avec un faux qui renvoie des réponses écrites d'avance.
/// C'est le même rôle que <c>ITextGenerator</c> dans le firmware.
/// </remarks>
public interface IResponseGenerator
{
    /// <summary>Produit la réponse à une entrée.</summary>
    GeneratedResponse Generate(string input);
}

/// <summary>Répond avec un modèle chargé dans le moteur du module 1.</summary>
public sealed class ModelResponseGenerator : IResponseGenerator
{
    private readonly ITransformer _transformer;
    private readonly BpeTokenizer _tokenizer;
    private readonly TokenGenerator _generator;
    private readonly int _maxNewTokens;

    /// <summary>Prépare la génération.</summary>
    /// <param name="transformer">Modèle chargé.</param>
    /// <param name="tokenizer">Tokenizer du MÊME entraînement que le modèle.</param>
    /// <param name="sampler">Stratégie de choix des tokens (température 0 = toujours le plus probable).</param>
    /// <param name="maxNewTokens">Nombre maximal de tokens que le modèle peut écrire avant d'être coupé.</param>
    public ModelResponseGenerator(ITransformer transformer, BpeTokenizer tokenizer, Sampler sampler, int maxNewTokens)
    {
        ArgumentOutOfRangeException.ThrowIfNegativeOrZero(maxNewTokens);
        _transformer = transformer;
        _tokenizer = tokenizer;
        _generator = new TokenGenerator(transformer, sampler);
        _maxNewTokens = maxNewTokens;
    }

    /// <inheritdoc />
    public GeneratedResponse Generate(string input)
    {
        IReadOnlyList<int> prompt = _tokenizer.Encode(input, addBos: true, addEos: false);

        // Nombre total d'appels au modèle : ceux qui lisent l'entrée, plus ceux qui écrivent.
        int steps = Math.Min(prompt.Count - 1 + _maxNewTokens, _transformer.Config.SeqLen);

        // Generate renvoie les tokens de l'entrée (sauf BOS) puis ceux du modèle. On remet BOS
        // en tête : c'est lui qui fait retirer au décodeur l'espace ajoutée devant le texte.
        List<int> tokens = [prompt[0]];
        tokens.AddRange(_generator.Generate(prompt, steps));

        // Arrêt sur BOS = la boucle est sortie avant d'avoir épuisé ses tours.
        bool finished = tokens.Count - 1 < steps;
        int generated = Math.Max(0, tokens.Count - prompt.Count);

        string text = _tokenizer.Decode(tokens);

        // Le texte décodé commence par l'entrée, suivie d'une espace, puis de la phrase.
        // Si ce n'est pas le cas, on garde tout : le juge le signalera comme mal formé.
        string output = text.StartsWith(input, StringComparison.Ordinal) ? text[input.Length..] : text;
        if (output.StartsWith(' '))
        {
            output = output[1..];
        }

        return new GeneratedResponse(output, finished, generated);
    }
}
