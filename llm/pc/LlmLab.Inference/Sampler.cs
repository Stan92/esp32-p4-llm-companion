namespace LlmLab.Inference;

/// <summary>
/// Un candidat pendant le tri du top-p : un token et sa probabilité
/// (<c>ProbIndex</c> dans <c>run.c</c>).
/// </summary>
/// <param name="Probability">Probabilité du token.</param>
/// <param name="Index">Identifiant du token.</param>
public readonly record struct TokenProbability(float Probability, int Index);

/// <summary>
/// L'échantillonneur : choisit le token suivant à partir des logits
/// (étape 6 du module 1).
/// </summary>
/// <remarks>
/// <para>
/// <see cref="Transformer.Forward"/> donne un score par token. Il reste à en CHOISIR
/// un. Trois stratégies, comme dans <c>run.c</c> :
/// </para>
/// <list type="bullet">
/// <item><b>Argmax</b> (température 0) : toujours le token le mieux noté. Aucun hasard.</item>
/// <item><b>Tirage au sort</b> : chaque token a une chance égale à sa probabilité.
/// La <b>température</b> règle l'audace du tirage.</item>
/// <item><b>Top-p</b> : tirage au sort, mais seulement parmi les tokens les plus
/// probables. Les tokens très improbables sont exclus.</item>
/// </list>
/// </remarks>
public sealed class Sampler
{
    private readonly XorShiftRandom _random;

    /// <summary>
    /// Tampon de travail du top-p, alloué une seule fois
    /// (<c>probindex</c> dans <c>run.c</c>).
    /// </summary>
    private readonly TokenProbability[] _candidates;

    /// <summary>Crée un échantillonneur.</summary>
    /// <param name="vocabSize">Taille du vocabulaire (nombre de logits).</param>
    /// <param name="temperature">
    /// 0 = argmax (déterministe) ; 1 = probabilités du modèle telles quelles ;
    /// entre les deux = plus prudent. Au-delà de 1, le texte devient incohérent.
    /// </param>
    /// <param name="topP">
    /// Part de probabilité gardée par le top-p, entre 0 et 1. 0,9 = on garde les tokens
    /// les plus probables jusqu'à couvrir 90 %. 0 ou 1 = top-p désactivé.
    /// </param>
    /// <param name="seed">
    /// Graine du générateur aléatoire. Même graine = même texte. 0 = graine tirée de
    /// l'horloge (texte différent à chaque lancement), comme dans <c>run.c</c>.
    /// </param>
    /// <exception cref="ArgumentOutOfRangeException">Un paramètre est hors limites.</exception>
    public Sampler(int vocabSize, float temperature = 1.0f, float topP = 0.9f, ulong seed = 0)
    {
        ArgumentOutOfRangeException.ThrowIfNegativeOrZero(vocabSize);

        // « !(x >= 0) » plutôt que « x < 0 » : cela refuse aussi NaN, pour qui
        // toutes les comparaisons sont fausses.
        if (!(temperature >= 0f) || float.IsInfinity(temperature))
        {
            throw new ArgumentOutOfRangeException(nameof(temperature), temperature, "La température doit être positive ou nulle.");
        }

        if (!(topP >= 0f && topP <= 1f))
        {
            throw new ArgumentOutOfRangeException(nameof(topP), topP, "Le top-p doit être entre 0 et 1.");
        }

        VocabSize = vocabSize;
        Temperature = temperature;
        TopP = topP;
        Seed = seed != 0 ? seed : (ulong)DateTimeOffset.UtcNow.ToUnixTimeSeconds();

        _random = new XorShiftRandom(Seed);
        _candidates = new TokenProbability[vocabSize];
    }

    /// <summary>Taille du vocabulaire.</summary>
    public int VocabSize { get; }

    /// <summary>Température (0 = argmax).</summary>
    public float Temperature { get; }

    /// <summary>Seuil du top-p (0 ou 1 = désactivé).</summary>
    public float TopP { get; }

    /// <summary>Graine réellement utilisée (utile pour rejouer une génération).</summary>
    public ulong Seed { get; }

    /// <summary>
    /// Choisit le token suivant. Traduction de la fonction <c>sample</c> de <c>run.c</c>.
    /// </summary>
    /// <param name="logits">
    /// Les logits renvoyés par <see cref="Transformer.Forward"/>. ATTENTION : si la
    /// température n'est pas 0, ils sont transformés EN PLACE en probabilités.
    /// </param>
    /// <returns>L'identifiant du token choisi.</returns>
    /// <exception cref="ArgumentException">Le nombre de logits n'est pas <see cref="VocabSize"/>.</exception>
    public int Sample(Span<float> logits)
    {
        if (logits.Length != VocabSize)
        {
            throw new ArgumentException($"{VocabSize} logits attendus, {logits.Length} reçus.", nameof(logits));
        }

        // Température 0 : pas de hasard, on prend le meilleur score.
        // (Inutile de passer par la softmax : elle ne change pas le classement.)
        if (Temperature == 0f)
        {
            return ArgMax(logits);
        }

        // 1. Appliquer la température : diviser tous les logits.
        //    T < 1 → les écarts entre scores GRANDISSENT → le favori domine davantage.
        //    T > 1 → les écarts RÉTRÉCISSENT → les outsiders ont plus de chances.
        for (int i = 0; i < logits.Length; i++)
        {
            logits[i] /= Temperature;
        }

        // 2. Scores → probabilités (somme = 1).
        MathOps.Softmax(logits);

        // 3. Tirer un nombre au hasard entre 0 et 1 : la « pièce » (coin) qui décide.
        float coin = _random.NextSingle();

        // 4. Choisir le token avec cette pièce, avec ou sans top-p.
        if (TopP <= 0f || TopP >= 1f)
        {
            return SampleFromDistribution(logits, coin);
        }

        return SampleTopP(logits, TopP, coin, _candidates);
    }

    /// <summary>
    /// Argmax : indice de la plus grande valeur (<c>sample_argmax</c> dans <c>run.c</c>).
    /// En cas d'égalité, le premier trouvé gagne.
    /// </summary>
    /// <exception cref="ArgumentException">Le tableau est vide.</exception>
    public static int ArgMax(ReadOnlySpan<float> values)
    {
        if (values.IsEmpty)
        {
            throw new ArgumentException("Il faut au moins une valeur.", nameof(values));
        }

        int best = 0;
        for (int i = 1; i < values.Length; i++)
        {
            if (values[i] > values[best])
            {
                best = i;
            }
        }

        return best;
    }

    /// <summary>
    /// Tirage au sort selon des probabilités (<c>sample_mult</c> dans <c>run.c</c>).
    /// </summary>
    /// <remarks>
    /// Image : une règle de longueur 1, découpée en segments. Chaque token a un segment
    /// de longueur égale à sa probabilité. On pose le doigt à l'endroit
    /// <paramref name="coin"/> : le segment touché désigne le token. Un token à 60 % a
    /// un segment de 0,6 : il est touché 6 fois sur 10.
    /// </remarks>
    /// <param name="probabilities">Probabilités (somme = 1).</param>
    /// <param name="coin">Nombre au hasard dans [0, 1[.</param>
    /// <exception cref="ArgumentException">Le tableau est vide.</exception>
    public static int SampleFromDistribution(ReadOnlySpan<float> probabilities, float coin)
    {
        if (probabilities.IsEmpty)
        {
            throw new ArgumentException("Il faut au moins une probabilité.", nameof(probabilities));
        }

        // « cdf » = somme cumulée : la position de la fin du segment en cours.
        float cdf = 0.0f;
        for (int i = 0; i < probabilities.Length; i++)
        {
            cdf += probabilities[i];
            if (coin < cdf)
            {
                return i;
            }
        }

        // Les arrondis peuvent donner une somme de 0,9999999 : si la pièce tombe
        // juste après, on rend le dernier token.
        return probabilities.Length - 1;
    }

    /// <summary>
    /// Top-p, ou « nucleus sampling » (<c>sample_topp</c> dans <c>run.c</c>) : tirage au
    /// sort limité au plus petit groupe de tokens dont les probabilités cumulées
    /// dépassent <paramref name="topP"/>.
    /// </summary>
    /// <remarks>
    /// Sans top-p, les centaines de tokens très improbables pèsent ensemble quelques
    /// pour cent : de temps en temps, l'un d'eux est tiré et le texte déraille.
    /// Le top-p coupe cette « queue ».
    /// </remarks>
    /// <param name="probabilities">Probabilités (somme = 1).</param>
    /// <param name="topP">Seuil, strictement entre 0 et 1.</param>
    /// <param name="coin">Nombre au hasard dans [0, 1[.</param>
    /// <param name="candidates">Tampon de travail, au moins aussi long que <paramref name="probabilities"/>.</param>
    /// <exception cref="ArgumentException">Tableau vide ou tampon trop petit.</exception>
    public static int SampleTopP(ReadOnlySpan<float> probabilities, float topP, float coin, Span<TokenProbability> candidates)
    {
        int n = probabilities.Length;
        if (n == 0)
        {
            throw new ArgumentException("Il faut au moins une probabilité.", nameof(probabilities));
        }

        if (candidates.Length < n)
        {
            throw new ArgumentException("Le tampon doit être au moins aussi long que les probabilités.", nameof(candidates));
        }

        // 1. Pré-filtrage, pour trier moins d'éléments. Un token dont la probabilité
        //    est inférieure à (1 − topP) / (n − 1) ne peut pas faire partie du groupe
        //    gardé : même si tous les autres étaient aussi petits que lui, ils ne
        //    pèseraient pas plus de (1 − topP) à eux tous.
        float cutoff = (1.0f - topP) / (n - 1);
        int count = 0;
        for (int i = 0; i < n; i++)
        {
            if (probabilities[i] >= cutoff)
            {
                candidates[count++] = new TokenProbability(probabilities[i], i);
            }
        }

        // Cas limite (impossible avec de vraies probabilités, où au moins un token
        // dépasse le seuil) : on se rabat sur le tirage simple.
        if (count == 0)
        {
            return SampleFromDistribution(probabilities, coin);
        }

        // 2. Trier les candidats du plus probable au moins probable.
        //    À égalité de probabilité, le plus petit identifiant passe devant : le
        //    résultat est ainsi le même à chaque exécution. (Le qsort de run.c ne
        //    garantit aucun ordre dans ce cas, très rare avec des float.)
        Span<TokenProbability> sorted = candidates[..count];
        sorted.Sort(static (a, b) =>
        {
            int byProbability = b.Probability.CompareTo(a.Probability);   // décroissant
            return byProbability != 0 ? byProbability : a.Index.CompareTo(b.Index);
        });

        // 3. Avancer dans la liste en cumulant les probabilités, et s'arrêter dès
        //    que le cumul dépasse topP : tout ce qui suit est écarté.
        float cumulative = 0.0f;
        int lastIndex = count - 1;   // si les arrondis empêchent de dépasser topP : on garde tout
        for (int i = 0; i < count; i++)
        {
            cumulative += sorted[i].Probability;
            if (cumulative > topP)
            {
                lastIndex = i;
                break;
            }
        }

        // 4. Tirage au sort dans le groupe gardé. Ses probabilités ne font plus 1
        //    mais « cumulative » : on ramène la pièce à cette échelle (la règle
        //    mesure maintenant « cumulative » au lieu de 1).
        float r = coin * cumulative;
        float cdf = 0.0f;
        for (int i = 0; i <= lastIndex; i++)
        {
            cdf += sorted[i].Probability;
            if (r < cdf)
            {
                return sorted[i].Index;
            }
        }

        return sorted[lastIndex].Index;   // en cas d'arrondi
    }
}
