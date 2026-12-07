namespace LlmLab.Inference;

/// <summary>
/// Un tableau de nombres quantifiés : des entiers de -127 à 127, et un facteur d'échelle
/// par groupe d'entiers. La vraie valeur est <c>entier × échelle de son groupe</c>.
/// </summary>
/// <remarks>
/// Exemple avec des groupes de 4 : les valeurs 0,50 ; -0,25 ; 0,10 ; 0,00 ont pour plus grande
/// valeur absolue 0,50. L'échelle du groupe vaut 0,50 / 127. Les entiers stockés sont
/// 127 ; -64 ; 25 ; 0. On retrouve 0,50 ; -0,252 ; 0,098 ; 0 : presque les valeurs d'origine,
/// avec 1 octet par nombre au lieu de 4.
/// </remarks>
/// <param name="Values">Les entiers (<c>sbyte</c> = entier signé de 8 bits, le <c>int8</c> des autres langages).</param>
/// <param name="Scales">L'échelle de chaque groupe : <c>Values.Length / taille de groupe</c> éléments.</param>
public sealed record QuantizedTensor(sbyte[] Values, float[] Scales);

/// <summary>
/// Les opérations sur des nombres quantifiés, traduites de <c>runq.c</c>
/// (<c>quantize</c>, <c>dequantize</c>, <c>matmul</c>).
/// </summary>
public static class QuantizedOps
{
    /// <summary>Plus grande valeur d'un entier quantifié : on utilise -127 à 127 (symétrique), pas -128.</summary>
    private const float MaxQuantized = 127.0f;

    /// <summary>Retrouve les float : <c>x[i] = entier[i] × échelle du groupe de i</c>.</summary>
    public static void Dequantize(Span<float> output, QuantizedTensor tensor, int groupSize)
    {
        for (int i = 0; i < output.Length; i++)
        {
            output[i] = tensor.Values[i] * tensor.Scales[i / groupSize];
        }
    }

    /// <summary>
    /// Quantifie les <paramref name="count"/> premiers float de <paramref name="x"/> dans <paramref name="output"/>.
    /// </summary>
    /// <remarks>
    /// C'est ce qui distingue ce moteur : avant CHAQUE multiplication de matrice, le vecteur
    /// d'entrée est lui aussi converti en entiers. La multiplication se fait alors entre entiers,
    /// ce qui est le calcul le moins cher pour un petit processeur.
    /// </remarks>
    public static void Quantize(QuantizedTensor output, ReadOnlySpan<float> x, int count, int groupSize)
    {
        int groupCount = count / groupSize;
        for (int group = 0; group < groupCount; group++)
        {
            ReadOnlySpan<float> values = x.Slice(group * groupSize, groupSize);

            // 1. La plus grande valeur absolue du groupe fixe son échelle.
            float max = 0.0f;
            foreach (float value in values)
            {
                float magnitude = MathF.Abs(value);
                if (magnitude > max)
                {
                    max = magnitude;
                }
            }

            float scale = max / MaxQuantized;
            output.Scales[group] = scale;

            // Groupe entièrement nul : l'échelle vaut 0 et la division ci-dessous donnerait 0 / 0.
            // On écrit des zéros (runq.c ne traite pas ce cas ; le résultat du calcul est le même,
            // puisque tout est ensuite multiplié par une échelle nulle).
            if (scale == 0.0f)
            {
                output.Values.AsSpan(group * groupSize, groupSize).Clear();
                continue;
            }

            // 2. Chaque valeur devient l'entier le plus proche de valeur / échelle.
            //    AwayFromZero : 2,5 s'arrondit à 3 et -2,5 à -3, comme round() en C.
            //    (Par défaut, .NET arrondit 2,5 à 2 : l'arrondi « au pair le plus proche ».)
            for (int i = 0; i < groupSize; i++)
            {
                output.Values[group * groupSize + i] =
                    (sbyte)MathF.Round(values[i] / scale, MidpointRounding.AwayFromZero);
            }
        }
    }

    /// <summary>
    /// Produit matrice × vecteur entre nombres quantifiés : <c>output (d) = w (d × n) × x (n)</c>.
    /// </summary>
    /// <remarks>
    /// Pour chaque groupe, on additionne des produits d'ENTIERS (exact, sans arrondi), puis on
    /// remet le total à l'échelle une seule fois : <c>somme × échelle du poids × échelle de x</c>.
    /// <paramref name="n"/> doit être un multiple de <paramref name="groupSize"/> : sinon la fin
    /// de chaque ligne serait ignorée et les échelles décalées (c'est le piège de <c>runq.c</c>).
    /// </remarks>
    public static void MatMul(Span<float> output, QuantizedTensor x, QuantizedTensor w, int n, int d, int groupSize)
    {
        if (n % groupSize != 0)
        {
            throw new ArgumentException($"n ({n}) doit être un multiple de la taille de groupe ({groupSize}).", nameof(n));
        }

        sbyte[] xValues = x.Values;
        sbyte[] wValues = w.Values;

        for (int i = 0; i < d; i++)
        {
            int rowStart = i * n;
            float value = 0.0f;

            for (int j = 0; j < n; j += groupSize)
            {
                // Somme de produits d'entiers : au pire 64 × 127 × 127, très loin de déborder d'un int.
                int sum = 0;
                for (int k = 0; k < groupSize; k++)
                {
                    sum += xValues[j + k] * wValues[rowStart + j + k];
                }

                value += sum * w.Scales[(rowStart + j) / groupSize] * x.Scales[j / groupSize];
            }

            output[i] = value;
        }
    }
}
