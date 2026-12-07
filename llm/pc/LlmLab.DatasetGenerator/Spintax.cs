using System.Text;

namespace LlmLab.DatasetGenerator;

/// <summary>
/// Variantes écrites dans la phrase elle-même : <c>{C'est parti|En route} pour &lt;MIN&gt; !</c>
/// donne au hasard « C'est parti pour … » ou « En route pour … ».
/// </summary>
/// <remarks>
/// Cette notation s'appelle couramment « spintax ». Elle multiplie la variété à peu de frais :
/// une phrase avec deux groupes de 3 variantes produit 3 × 3 = 9 phrases différentes.
/// Une variante peut être vide : <c>Bravo{ Stan|} !</c> donne « Bravo Stan ! » ou « Bravo ! ».
/// Les groupes ne s'imbriquent pas (pas d'accolades dans des accolades).
/// </remarks>
public static class Spintax
{
    /// <summary>Remplace chaque groupe <c>{a|b|c}</c> par une de ses variantes, tirée au hasard.</summary>
    /// <param name="template">Phrase avec ou sans groupes.</param>
    /// <param name="random">Source de hasard (avec une graine fixe, le résultat est reproductible).</param>
    /// <exception cref="FormatException">Accolades mal fermées ou imbriquées.</exception>
    public static string Expand(string template, Random random)
    {
        var result = new StringBuilder(template.Length);
        foreach (Part part in Parse(template))
        {
            // Texte fixe : une seule « variante ». Groupe : on en tire une.
            result.Append(part.Alternatives[random.Next(part.Alternatives.Count)]);
        }

        return result.ToString();
    }

    /// <summary>Toutes les phrases qu'un gabarit peut produire (utile pour reconnaître une réponse du modèle).</summary>
    public static IReadOnlyList<string> ExpandAll(string template)
    {
        // On part d'une phrase vide et, morceau après morceau, on la prolonge par chaque variante :
        // 1 phrase, puis 2, puis 2 x 3 = 6... C'est un produit cartésien.
        List<string> results = [string.Empty];
        foreach (Part part in Parse(template))
        {
            var next = new List<string>(results.Count * part.Alternatives.Count);
            foreach (string start in results)
            {
                foreach (string alternative in part.Alternatives)
                {
                    next.Add(start + alternative);
                }
            }

            results = next;
        }

        return results;
    }

    /// <summary>Nombre de phrases différentes qu'un gabarit peut produire (produit des tailles des groupes).</summary>
    public static long CountVariants(string template)
    {
        long count = 1;
        foreach (Part part in Parse(template))
        {
            count *= part.Alternatives.Count;
        }

        return count;
    }

    /// <summary>Un morceau de gabarit : soit un texte fixe (1 variante), soit un groupe (plusieurs).</summary>
    private readonly record struct Part(IReadOnlyList<string> Alternatives);

    /// <summary>Découpe le gabarit en morceaux, de gauche à droite.</summary>
    private static List<Part> Parse(string template)
    {
        var parts = new List<Part>();
        int position = 0;
        while (position < template.Length)
        {
            int open = template.IndexOf('{', position);
            int strayClose = template.IndexOf('}', position);

            // Une « } » avant toute « { » : accolade fermante orpheline.
            if (strayClose >= 0 && (open < 0 || strayClose < open))
            {
                throw new FormatException($"Accolade fermante sans ouvrante dans « {template} ».");
            }

            if (open < 0)
            {
                // Plus de groupe : le reste est du texte fixe.
                parts.Add(new Part([template[position..]]));
                break;
            }

            if (open > position)
            {
                parts.Add(new Part([template[position..open]]));
            }

            int close = template.IndexOf('}', open);
            if (close < 0)
            {
                throw new FormatException($"Accolade ouvrante non fermée dans « {template} ».");
            }

            // [open+1 .. close] : l'intérieur du groupe, sans les accolades (syntaxe « range » de C#).
            string inside = template[(open + 1)..close];
            if (inside.Contains('{'))
            {
                throw new FormatException($"Groupes imbriqués non pris en charge dans « {template} ».");
            }

            parts.Add(new Part(inside.Split('|')));
            position = close + 1;
        }

        return parts;
    }
}
