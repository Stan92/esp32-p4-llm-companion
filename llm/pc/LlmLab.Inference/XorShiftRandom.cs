namespace LlmLab.Inference;

/// <summary>
/// Générateur de nombres pseudo-aléatoires « xorshift* », identique à celui de
/// <c>run.c</c> (<c>random_u32</c> et <c>random_f32</c>).
/// </summary>
/// <remarks>
/// <para>
/// Un ordinateur ne sait pas tirer au hasard : il CALCULE une suite de nombres qui
/// « a l'air » aléatoire, à partir d'un nombre de départ, la <b>graine</b> (seed).
/// Même graine → même suite, toujours. C'est ce qui permet de rejouer exactement
/// une génération de texte, et de comparer le C# à <c>run.c</c>.
/// </para>
/// <para>
/// Pourquoi ne pas utiliser <see cref="System.Random"/> ? Son algorithme est
/// différent : avec la même graine, il donnerait d'autres nombres que <c>run.c</c>,
/// donc d'autres textes. Et ce générateur-ci tient en 4 lignes, faciles à réécrire
/// en C++ sur la carte.
/// </para>
/// </remarks>
public sealed class XorShiftRandom
{
    /// <summary>L'état interne : 64 bits qui changent à chaque tirage.</summary>
    private ulong _state;

    /// <summary>Crée un générateur à partir d'une graine.</summary>
    /// <param name="seed">Graine, différente de 0.</param>
    /// <exception cref="ArgumentOutOfRangeException">La graine vaut 0.</exception>
    public XorShiftRandom(ulong seed)
    {
        // Avec un état à 0, les décalages et les « ou exclusifs » ci-dessous
        // donnent toujours 0 : le générateur resterait bloqué.
        if (seed == 0)
        {
            throw new ArgumentOutOfRangeException(nameof(seed), "La graine doit être différente de 0.");
        }

        _state = seed;
    }

    /// <summary>Tire un entier non signé de 32 bits.</summary>
    public uint NextUInt32()
    {
        // « >> » et « << » décalent les bits vers la droite ou la gauche ;
        // « ^ » est le OU EXCLUSIF bit à bit. Ces trois lignes mélangent les bits
        // de l'état avec eux-mêmes (d'où le nom « xor-shift »).
        _state ^= _state >> 12;
        _state ^= _state << 25;
        _state ^= _state >> 27;

        // Multiplication par une grande constante pour brouiller encore, puis on garde
        // les 32 bits de poids fort (les mieux mélangés).
        // En C#, une multiplication de ulong qui déborde « reboucle » sans erreur
        // (comme en C), sauf dans un bloc « checked ».
        return (uint)((_state * 0x2545F4914F6CDD1DUL) >> 32);
    }

    /// <summary>Tire un nombre décimal dans [0, 1[ : 0 inclus, 1 exclu.</summary>
    public float NextSingle()
    {
        // On garde 24 bits (>> 8), soit un entier de 0 à 16 777 215, qu'on divise
        // par 16 777 216 = 2^24. Pourquoi 24 bits ? C'est la précision d'un float :
        // au-delà, deux entiers voisins donneraient le même float.
        return (NextUInt32() >> 8) / 16777216.0f;
    }
}
