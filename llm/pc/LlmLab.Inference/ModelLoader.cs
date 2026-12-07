namespace LlmLab.Inference;

/// <summary>Charge un modèle sans que l'appelant ait à connaître son format.</summary>
public static class ModelLoader
{
    /// <summary>
    /// Charge un fichier modèle : int8 s'il commence par le nombre magique « ak42 »,
    /// float sinon (le format du module 1, qui n'a pas de nombre magique).
    /// </summary>
    /// <param name="path">Fichier modèle.</param>
    /// <param name="matMulKind">Version de MatMul pour un modèle float (ignoré en int8).</param>
    public static ITransformer Load(string path, MatMulKind matMulKind = MatMulKind.Scalar) =>
        QuantizedTransformer.IsQuantizedFile(path)
            ? QuantizedTransformer.Load(path)
            : Transformer.Load(path, matMulKind);
}
