namespace LlmLab.Inference;

/// <summary>
/// Ce que la génération attend d'un modèle : sa configuration, et le calcul des logits
/// d'un token à une position.
/// </summary>
/// <remarks>
/// Deux moteurs implémentent cette interface : <see cref="Transformer"/> (poids en float,
/// module 1) et <see cref="QuantizedTransformer"/> (poids en int8, module 3). Le reste du
/// programme (<see cref="TokenGenerator"/>, le banc d'évaluation) ne voit que l'interface
/// et fonctionne donc avec les deux.
/// </remarks>
public interface ITransformer
{
    /// <summary>La configuration du modèle (tailles, nombre de couches…).</summary>
    ModelConfig Config { get; }

    /// <summary>
    /// Calcule les logits du token placé à cette position. Les positions doivent être
    /// présentées dans l'ordre ; le tableau renvoyé est un tampon interne, réécrit à l'appel suivant.
    /// </summary>
    float[] Forward(int token, int position);
}
