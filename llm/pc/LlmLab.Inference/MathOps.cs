using System.Numerics;
using System.Runtime.InteropServices;

namespace LlmLab.Inference;

/// <summary>
/// Les briques mathématiques du transformer (étape 4 du module 1).
/// </summary>
/// <remarks>
/// <para>
/// Chaque méthode correspond à un morceau de <c>reference/llama2.c/run.c</c> :
/// <c>rmsnorm</c>, <c>softmax</c> et <c>matmul</c> sont des fonctions à part entière ;
/// SiLU/SwiGLU et RoPE sont écrits directement dans <c>forward</c>, on les isole ici
/// pour pouvoir les tester une par une.
/// </para>
/// <para>
/// Pourquoi des <see cref="Span{T}"/> et pas des <c>float[]</c> ? Tous les poids du
/// modèle seront dans UN seul grand tableau. Un <c>Span</c> est une « fenêtre » sur une
/// portion de tableau, sans copie : c'est l'équivalent sûr du couple
/// « pointeur + longueur » du C (<c>float* x, int size</c>). <c>ReadOnlySpan</c> = la
/// méthode promet de ne pas modifier (comme <c>const float*</c> en C++).
/// </para>
/// <para>
/// Tous les calculs sont en <c>float</c> (32 bits) avec <see cref="MathF"/>, et pas en
/// <c>double</c> avec <see cref="Math"/> : c'est indispensable pour obtenir les mêmes
/// logits que <c>run.c</c>, qui utilise <c>sqrtf</c>, <c>expf</c>, <c>powf</c>…
/// </para>
/// </remarks>
public static class MathOps
{
    /// <summary>
    /// Petite constante ajoutée dans RMSNorm pour ne jamais diviser par zéro
    /// (même valeur que dans <c>run.c</c> : <c>1e-5f</c>).
    /// </summary>
    private const float RmsNormEpsilon = 1e-5f;

    /// <summary>Base des fréquences de RoPE (<c>10000.0f</c> dans <c>run.c</c>).</summary>
    private const float RopeBase = 10000.0f;

    // =========================================================================
    // RMSNorm
    // =========================================================================

    /// <summary>
    /// RMSNorm : ramène le vecteur à une « taille » proche de 1, puis applique un gain
    /// appris par composante. <c>output[i] = weight[i] * x[i] / sqrt(moyenne(x²) + 1e-5)</c>.
    /// </summary>
    /// <param name="output">Résultat (même longueur que <paramref name="x"/>). Peut être le même tampon que <paramref name="x"/>.</param>
    /// <param name="x">Vecteur à normaliser.</param>
    /// <param name="weight">Gains appris (un par composante), lus dans le fichier modèle.</param>
    /// <exception cref="ArgumentException">Les trois vecteurs n'ont pas la même longueur.</exception>
    public static void RmsNorm(Span<float> output, ReadOnlySpan<float> x, ReadOnlySpan<float> weight)
    {
        if (output.Length != x.Length || weight.Length != x.Length)
        {
            throw new ArgumentException("output, x et weight doivent avoir la même longueur.");
        }

        // 1. Somme des carrés de toutes les composantes.
        //    Élever au carré rend tout positif : +3 et -3 « pèsent » pareil.
        float sumOfSquares = 0.0f;
        for (int j = 0; j < x.Length; j++)
        {
            sumOfSquares += x[j] * x[j];
        }

        // 2. Moyenne des carrés, puis racine : c'est la « RMS » (Root Mean Square),
        //    la taille typique d'une composante du vecteur.
        //    L'epsilon évite une division par zéro si le vecteur est entièrement nul.
        //    On calcule 1/RMS une seule fois : une multiplication coûte moins cher
        //    qu'une division, et on en fait une par composante juste après.
        float inverseRms = 1.0f / MathF.Sqrt(sumOfSquares / x.Length + RmsNormEpsilon);

        // 3. Normaliser (x * 1/RMS), puis appliquer le gain appris.
        //    L'ordre des parenthèses est celui de run.c : weight[j] * (ss * x[j]).
        //    En float, (a*b)*c et a*(b*c) peuvent différer au dernier bit.
        for (int j = 0; j < x.Length; j++)
        {
            output[j] = weight[j] * (inverseRms * x[j]);
        }
    }

    // =========================================================================
    // Softmax
    // =========================================================================

    /// <summary>
    /// Softmax, en place : transforme des scores quelconques en probabilités
    /// (toutes entre 0 et 1, somme = 1). <c>x[i] = e^x[i] / somme(e^x[j])</c>.
    /// </summary>
    /// <remarks>
    /// Version stable : on soustrait le maximum avant l'exponentielle, sinon
    /// <c>e^1000</c> déborde en <c>Infinity</c> et le résultat devient <c>NaN</c>.
    /// Le résultat est mathématiquement identique.
    /// </remarks>
    /// <param name="x">Les scores en entrée, remplacés par les probabilités. Un span vide est laissé tel quel.</param>
    public static void Softmax(Span<float> x)
    {
        if (x.IsEmpty)
        {
            return;
        }

        // 1. Chercher le plus grand score.
        float max = x[0];
        for (int i = 1; i < x.Length; i++)
        {
            if (x[i] > max)
            {
                max = x[i];
            }
        }

        // 2. Exponentielle de (score - max) et somme.
        //    Après la soustraction, le plus grand score vaut 0 → e^0 = 1, et tous les
        //    autres sont négatifs → entre 0 et 1. Aucun débordement possible.
        float sum = 0.0f;
        for (int i = 0; i < x.Length; i++)
        {
            x[i] = MathF.Exp(x[i] - max);
            sum += x[i];
        }

        // 3. Diviser par la somme : le total fait maintenant 1.
        //    sum >= 1 (il contient au moins le e^0 du maximum) : pas de division par zéro.
        for (int i = 0; i < x.Length; i++)
        {
            x[i] /= sum;
        }
    }

    // =========================================================================
    // MatMul
    // =========================================================================

    /// <summary>
    /// Produit matrice × vecteur : <c>output (d) = W (d × n) · x (n)</c>.
    /// </summary>
    /// <remarks>
    /// C'est LA fonction du LLM : presque tout le temps de calcul se passe ici.
    /// La matrice est stockée « à plat », ligne par ligne, dans un tableau à une
    /// dimension : l'élément (ligne i, colonne j) est à l'indice <c>i * n + j</c>.
    /// </remarks>
    /// <param name="output">Résultat : <paramref name="d"/> nombres. Ne doit PAS être le même tampon que <paramref name="x"/>.</param>
    /// <param name="x">Vecteur d'entrée : <paramref name="n"/> nombres.</param>
    /// <param name="w">Matrice à plat : au moins <paramref name="d"/> × <paramref name="n"/> nombres.</param>
    /// <param name="n">Nombre de colonnes de W = taille de l'entrée.</param>
    /// <param name="d">Nombre de lignes de W = taille de la sortie.</param>
    /// <exception cref="ArgumentException">Un des tampons est trop petit pour <paramref name="n"/> et <paramref name="d"/>.</exception>
    public static void MatMul(Span<float> output, ReadOnlySpan<float> x, ReadOnlySpan<float> w, int n, int d)
    {
        if (x.Length < n || output.Length < d || w.Length < (long)d * n)
        {
            throw new ArgumentException("Tampons trop petits : il faut x >= n, output >= d et w >= d × n.");
        }

        // Une ligne de la matrice produit UN nombre de sortie.
        for (int i = 0; i < d; i++)
        {
            // Fenêtre sur la ligne i (n nombres à partir de i * n), sans copie.
            // En C : le pointeur « w + i * n ».
            ReadOnlySpan<float> row = w.Slice(i * n, n);

            // Produit scalaire de la ligne avec x : on multiplie terme à terme
            // et on additionne. Résultat élevé = la ligne et x « se ressemblent ».
            float value = 0.0f;
            for (int j = 0; j < n; j++)
            {
                value += row[j] * x[j];
            }

            output[i] = value;
        }
    }

    /// <summary>
    /// Produit matrice × vecteur, version SIMD : même calcul que <see cref="MatMul"/>,
    /// mais plusieurs multiplications par instruction du processeur (étape 7).
    /// </summary>
    /// <remarks>
    /// <para>
    /// SIMD = <i>Single Instruction, Multiple Data</i> : « une instruction, plusieurs
    /// données ». Le processeur possède des registres larges (256 bits avec AVX2, soit
    /// 8 float) et des instructions qui traitent les 8 cases d'un coup.
    /// <see cref="Vector{T}"/> donne accès à ces registres sans écrire d'assembleur :
    /// le compilateur JIT choisit les instructions de la machine sur laquelle il tourne.
    /// </para>
    /// <para>
    /// ATTENTION : le résultat n'est pas identique au bit près à celui de
    /// <see cref="MatMul"/>. Mathématiquement c'est la même somme, mais les additions
    /// sont faites dans un autre ordre (8 sous-totaux en parallèle), et en float
    /// <c>(a + b) + c</c> n'est pas toujours égal à <c>a + (b + c)</c>. L'écart est de
    /// l'ordre du dernier chiffre significatif.
    /// </para>
    /// </remarks>
    /// <param name="output">Résultat : <paramref name="d"/> nombres. Ne doit PAS être le même tampon que <paramref name="x"/>.</param>
    /// <param name="x">Vecteur d'entrée : <paramref name="n"/> nombres.</param>
    /// <param name="w">Matrice à plat : au moins <paramref name="d"/> × <paramref name="n"/> nombres.</param>
    /// <param name="n">Nombre de colonnes de W = taille de l'entrée.</param>
    /// <param name="d">Nombre de lignes de W = taille de la sortie.</param>
    /// <exception cref="ArgumentException">Un des tampons est trop petit pour <paramref name="n"/> et <paramref name="d"/>.</exception>
    public static void MatMulSimd(Span<float> output, ReadOnlySpan<float> x, ReadOnlySpan<float> w, int n, int d)
    {
        if (x.Length < n || output.Length < d || w.Length < (long)d * n)
        {
            throw new ArgumentException("Tampons trop petits : il faut x >= n, output >= d et w >= d × n.");
        }

        // Nombre de float par registre : 8 avec AVX2, 4 avec SSE ou NEON (ARM)…
        // C'est une constante de la machine, connue seulement à l'exécution.
        int width = Vector<float>.Count;

        // Les n colonnes ne font pas forcément un nombre entier de paquets :
        // 172 colonnes = 21 paquets de 8 + 4 colonnes « en reste ».
        int vectorizedLength = n - n % width;

        // Regarder x comme une suite de paquets de `width` float, sans copie
        // (même principe que le MemoryMarshal.Cast de TransformerWeights.Load).
        ReadOnlySpan<Vector<float>> xVectors = MemoryMarshal.Cast<float, Vector<float>>(x[..vectorizedLength]);

        for (int i = 0; i < d; i++)
        {
            ReadOnlySpan<float> row = w.Slice(i * n, n);
            ReadOnlySpan<Vector<float>> rowVectors = MemoryMarshal.Cast<float, Vector<float>>(row[..vectorizedLength]);

            // L'accumulateur contient `width` sous-totaux, tous à zéro au départ.
            Vector<float> sums = Vector<float>.Zero;

            // À chaque tour : `width` multiplications et `width` additions,
            // en deux instructions au lieu de 2 × width.
            for (int j = 0; j < xVectors.Length; j++)
            {
                sums += rowVectors[j] * xVectors[j];
            }

            // Additionner les sous-totaux pour obtenir un seul nombre.
            float value = Vector.Sum(sums);

            // Le reste (moins de `width` colonnes) se calcule à l'ancienne.
            for (int j = vectorizedLength; j < n; j++)
            {
                value += row[j] * x[j];
            }

            output[i] = value;
        }
    }

    // =========================================================================
    // SiLU et SwiGLU
    // =========================================================================

    /// <summary>
    /// SiLU (aussi appelée « swish ») : <c>x * sigmoïde(x) = x / (1 + e^-x)</c>.
    /// </summary>
    /// <remarks>
    /// C'est la « non-linéarité » du MLP. Sans elle, enchaîner deux matrices reviendrait
    /// à une seule matrice : le modèle ne pourrait apprendre que des relations
    /// proportionnelles. Forme de la courbe : presque 0 pour les x très négatifs,
    /// presque x pour les x très positifs, avec une transition douce autour de 0.
    /// </remarks>
    public static float Silu(float x)
    {
        // La sigmoïde écrase n'importe quel nombre entre 0 et 1 :
        // un « variateur » qui laisse passer x plus ou moins.
        float sigmoid = 1.0f / (1.0f + MathF.Exp(-x));
        return x * sigmoid;
    }

    /// <summary>
    /// SwiGLU, en place : <c>hidden[i] = Silu(hidden[i]) * gate[i]</c>.
    /// </summary>
    /// <remarks>
    /// Dans le MLP, le vecteur passe par DEUX matrices en parallèle : <c>w1</c> donne
    /// <paramref name="hidden"/> et <c>w3</c> donne <paramref name="gate"/>. On applique
    /// SiLU au premier puis on multiplie terme à terme par le second, qui joue le rôle
    /// d'une « porte » (gate) : il amplifie, atténue ou inverse chaque composante.
    /// Correspond à la boucle « SwiGLU non-linearity » de <c>forward</c> dans <c>run.c</c>.
    /// </remarks>
    /// <param name="hidden">Sortie de <c>w1</c> (<c>hb</c> dans run.c), remplacée par le résultat.</param>
    /// <param name="gate">Sortie de <c>w3</c> (<c>hb2</c> dans run.c).</param>
    /// <exception cref="ArgumentException">Les deux vecteurs n'ont pas la même longueur.</exception>
    public static void SwiGlu(Span<float> hidden, ReadOnlySpan<float> gate)
    {
        if (hidden.Length != gate.Length)
        {
            throw new ArgumentException("hidden et gate doivent avoir la même longueur.");
        }

        for (int i = 0; i < hidden.Length; i++)
        {
            hidden[i] = Silu(hidden[i]) * gate[i];
        }
    }

    // =========================================================================
    // RoPE
    // =========================================================================

    /// <summary>
    /// RoPE (<i>Rotary Position Embedding</i>), en place : « tourne » le vecteur d'un
    /// angle qui dépend de la position du token, pour que l'attention sache à quelle
    /// distance se trouvent les tokens les uns des autres.
    /// </summary>
    /// <remarks>
    /// <para>
    /// Le vecteur est lu par paires de nombres (0,1), (2,3)… Chaque paire est vue comme
    /// un point (x, y) du plan, qu'on fait tourner autour de l'origine d'un angle
    /// <c>position × fréquence</c>. La fréquence dépend du rang de la paire DANS sa
    /// tête : les premières paires tournent vite (elles distinguent des positions
    /// voisines), les dernières très lentement (elles distinguent des positions
    /// éloignées) — comme les aiguilles des secondes, minutes et heures d'une horloge.
    /// </para>
    /// <para>
    /// Dans <c>run.c</c>, une seule boucle traite la requête Q et la clé K. Ici, on
    /// appelle la méthode deux fois : <c>Rope(q, pos, headSize)</c> puis
    /// <c>Rope(k, pos, headSize)</c>. Le résultat est le même, y compris quand K est
    /// plus court que Q (têtes KV partagées).
    /// </para>
    /// </remarks>
    /// <param name="vector">Q ou K : une ou plusieurs têtes mises bout à bout. Modifié en place.</param>
    /// <param name="position">Position du token dans la séquence (0 = premier token : aucune rotation).</param>
    /// <param name="headSize">Taille d'une tête (<see cref="ModelConfig.HeadSize"/>), paire.</param>
    /// <exception cref="ArgumentException"><paramref name="headSize"/> n'est pas pair et positif, ou la longueur du vecteur n'est pas paire.</exception>
    public static void Rope(Span<float> vector, int position, int headSize)
    {
        if (headSize <= 0 || headSize % 2 != 0)
        {
            throw new ArgumentException("headSize doit être pair et positif.", nameof(headSize));
        }

        if (vector.Length % 2 != 0)
        {
            throw new ArgumentException("La longueur du vecteur doit être paire.", nameof(vector));
        }

        // On avance de 2 en 2 : chaque tour traite la paire (i, i + 1).
        for (int i = 0; i < vector.Length; i += 2)
        {
            // Rang de la paire dans SA tête : le modulo fait repartir de 0 à chaque
            // nouvelle tête, donc toutes les têtes utilisent les mêmes fréquences.
            int indexInHead = i % headSize;

            // Fréquence : 1 pour la première paire, puis de plus en plus petite
            // (1 / 10000^(rang / headSize)).
            float frequency = 1.0f / MathF.Pow(RopeBase, indexInHead / (float)headSize);

            // Angle de rotation, en radians : proportionnel à la position.
            float angle = position * frequency;
            float cos = MathF.Cos(angle);
            float sin = MathF.Sin(angle);

            // Rotation d'un point (x, y) du plan — formule classique de géométrie :
            //   x' = x·cos − y·sin
            //   y' = x·sin + y·cos
            // On copie d'abord les deux valeurs : vector[i] est écrasé à la première
            // ligne alors qu'on a encore besoin de l'ancienne valeur pour la seconde.
            float v0 = vector[i];
            float v1 = vector[i + 1];
            vector[i] = v0 * cos - v1 * sin;
            vector[i + 1] = v0 * sin + v1 * cos;
        }
    }
}
