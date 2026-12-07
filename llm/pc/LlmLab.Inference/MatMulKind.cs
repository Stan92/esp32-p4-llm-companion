namespace LlmLab.Inference;

/// <summary>
/// Les versions disponibles du produit matrice × vecteur (étape 7 du module 1).
/// </summary>
public enum MatMulKind
{
    /// <summary>
    /// Une multiplication à la fois, dans l'ordre de <c>run.c</c>
    /// (<see cref="MathOps.MatMul"/>). C'est la version de RÉFÉRENCE : ses résultats
    /// sont identiques à ceux de <c>run.c</c>.
    /// </summary>
    Scalar,

    /// <summary>
    /// Plusieurs multiplications par instruction du processeur
    /// (<see cref="MathOps.MatMulSimd"/>). Plus rapide ; les additions ne sont pas
    /// faites dans le même ordre, donc les résultats peuvent différer au dernier chiffre.
    /// </summary>
    Simd,
}
