using System.Text;

namespace LlmLab.DatasetGenerator;

/// <summary>
/// Un hachage qui donne toujours le même résultat pour le même texte, d'un lancement à l'autre.
/// </summary>
/// <remarks>
/// Piège .NET : <c>string.GetHashCode()</c> change à CHAQUE lancement du programme (protection
/// contre certaines attaques). Il ne peut donc pas servir à répartir des exemples de façon
/// reproductible. On utilise ici FNV-1a (32 bits), un algorithme public très simple.
/// </remarks>
public static class StableHash
{
    /// <summary>Calcule le hachage FNV-1a 32 bits des octets UTF-8 du texte.</summary>
    public static uint Fnv1a(string text)
    {
        const uint offsetBasis = 2166136261; // valeur de départ fixée par l'algorithme
        const uint prime = 16777619;         // multiplicateur fixé par l'algorithme

        uint hash = offsetBasis;
        foreach (byte value in Encoding.UTF8.GetBytes(text))
        {
            hash ^= value;
            // unchecked : le dépassement de capacité est voulu, on garde les 32 bits de poids faible.
            hash = unchecked(hash * prime);
        }

        return hash;
    }
}
