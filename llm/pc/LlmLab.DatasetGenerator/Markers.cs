using System.Text.RegularExpressions;

namespace LlmLab.DatasetGenerator;

/// <summary>
/// Les marqueurs sont des emplacements laissés dans la phrase à la place des valeurs :
/// <c>Il fait &lt;TEMP_EXT&gt; dehors.</c> Le firmware remplacera le marqueur par la vraie valeur.
/// </summary>
/// <remarks>
/// Pourquoi : un micro-modèle recopie mal les chiffres. S'il n'écrit jamais de chiffre,
/// il ne peut pas en inventer. C'est l'astuce anti-hallucination du module 2.
/// <para>
/// Convention de ce projet : un marqueur représente la valeur AVEC son unité.
/// <c>&lt;TEMP_EXT&gt;</c> sera remplacé par « 9 degrés » (ou « 1 degré »), <c>&lt;MIN&gt;</c> par
/// « 25 minutes ». L'accord singulier/pluriel est ainsi fait par le code, qui ne se trompe pas.
/// </para>
/// </remarks>
public static partial class Markers
{
    // [GeneratedRegex] : le compilateur écrit le code de l'expression régulière à la compilation.
    // Plus rapide qu'un « new Regex(...) » et vérifié dès la compilation.
    [GeneratedRegex("<[A-Z][A-Z_]*>")]
    private static partial Regex MarkerRegex();

    /// <summary>Renvoie les marqueurs présents dans un texte, dans l'ordre, doublons compris.</summary>
    public static IReadOnlyList<string> Find(string text)
    {
        var found = new List<string>();
        foreach (Match match in MarkerRegex().Matches(text))
        {
            found.Add(match.Value);
        }

        return found;
    }

    /// <summary>
    /// Vérifie qu'une phrase respecte les règles du jeu de données ; renvoie <c>null</c> si tout va
    /// bien, sinon la description du problème.
    /// </summary>
    /// <param name="phrase">Phrase à vérifier (gabarit ou phrase finale).</param>
    /// <param name="allowedMarkers">Marqueurs autorisés : ceux des champs de la situation.</param>
    public static string? FindProblem(string phrase, IReadOnlyCollection<string> allowedMarkers)
    {
        // Règle 1 : aucun chiffre. Toute valeur passe par un marqueur.
        if (phrase.Any(char.IsDigit))
        {
            return "contient un chiffre (utiliser un marqueur)";
        }

        // Règle 2 : un marqueur doit correspondre à un champ de l'entrée, sinon le firmware
        // ne saurait pas par quoi le remplacer.
        foreach (string marker in Find(phrase))
        {
            if (!allowedMarkers.Contains(marker))
            {
                return $"utilise le marqueur {marker}, absent des champs de cette situation";
            }
        }

        // Règle 3 : pas de chevron isolé (marqueur mal écrit, ex. « <temp> » ou « <TEMP »).
        string withoutMarkers = MarkerRegex().Replace(phrase, string.Empty);
        if (withoutMarkers.Contains('<') || withoutMarkers.Contains('>'))
        {
            return "contient un chevron qui n'appartient pas à un marqueur valide (majuscules attendues)";
        }

        return null;
    }
}
