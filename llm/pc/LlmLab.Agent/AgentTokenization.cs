using LlmLab.DatasetGenerator.Agent;
using LlmLab.Tokenizer;

namespace LlmLab.Agent;

/// <summary>
/// Le découpage en tokens d'une ligne du mode agent, tel que le fait le C# : morceau par morceau.
/// </summary>
/// <remarks>
/// À l'entraînement, l'outil sentencepiece découpe chaque ligne ENTIÈRE. À l'usage, le texte
/// arrive par morceaux : la demande, puis ce que le modèle écrit, puis le résultat d'un outil…
/// Si les deux découpages différaient, le modèle recevrait des suites de tokens qu'il n'a jamais
/// vues. Cette classe sert à vérifier qu'ils sont identiques (étape 5 du module 4).
/// <para>
/// Les morceaux : la demande | <c>&lt;call&gt;</c> | le texte de l'appel | <c>&lt;result&gt;</c> |
/// le résultat et son « &gt; » | … | l'espace et la phrase.
/// </para>
/// </remarks>
public static class AgentTokenization
{
    /// <summary>Découpe une ligne complète morceau par morceau.</summary>
    /// <exception cref="FormatException">La ligne n'a pas la forme d'une ligne du mode agent.</exception>
    /// <exception cref="ArgumentException">Le vocabulaire ne contient pas les balises.</exception>
    public static List<int> EncodeLine(BpeTokenizer tokenizer, string line)
    {
        int callTag = tokenizer.FindToken(AgentFormat.CallTag);
        int resultTag = tokenizer.FindToken(AgentFormat.ResultTag);
        if (callTag == -1 || resultTag == -1)
        {
            throw new ArgumentException("Le vocabulaire ne contient pas les balises <call> et <result>.", nameof(tokenizer));
        }

        (string request, IReadOnlyList<ToolTurn> turns, string output) = AgentFormat.ParseLine(line);

        // La demande : début du texte, avec BOS et l'espace factice.
        List<int> tokens = [.. tokenizer.Encode(request, addBos: true, addEos: false)];

        foreach (ToolTurn turn in turns)
        {
            // Les balises ne passent jamais par l'encodeur : on ajoute leur numéro.
            tokens.Add(callTag);
            tokens.AddRange(Piece(turn.Call.ToString()));
            tokens.Add(resultTag);
            tokens.AddRange(Piece(turn.Result + AgentFormat.ResultEnd));
        }

        tokens.AddRange(Piece(" " + output));
        return tokens;

        // Un morceau à la suite : ni BOS, ni espace factice.
        IReadOnlyList<int> Piece(string text) =>
            tokenizer.Encode(text, addBos: false, addEos: false, addDummyPrefix: false);
    }

    /// <summary>Résultat de la comparaison avec le fichier de contrôle.</summary>
    /// <param name="Lines">Nombre de lignes comparées.</param>
    /// <param name="Differences">Une description par ligne découpée différemment.</param>
    public sealed record Report(int Lines, IReadOnlyList<string> Differences);

    /// <summary>
    /// Compare le découpage du C# à celui de sentencepiece, ligne par ligne.
    /// </summary>
    /// <param name="tokenizer">Tokenizer du mode agent.</param>
    /// <param name="checkLines">
    /// Lignes du fichier <c>tokcheck.tsv</c> écrit par <c>prepare_companion.py</c> : les numéros
    /// de tokens séparés par des espaces, une tabulation, le texte.
    /// </param>
    public static Report Check(BpeTokenizer tokenizer, IEnumerable<string> checkLines)
    {
        int count = 0;
        var differences = new List<string>();

        foreach (string checkLine in checkLines)
        {
            int tab = checkLine.IndexOf('\t');
            if (tab < 0)
            {
                continue;
            }

            count++;
            string text = checkLine[(tab + 1)..];
            int[] expected = [.. checkLine[..tab].Split(' ', StringSplitOptions.RemoveEmptyEntries).Select(int.Parse)];
            List<int> actual = EncodeLine(tokenizer, text);

            if (!actual.SequenceEqual(expected))
            {
                // Montre le premier endroit où les deux découpages se séparent.
                int at = 0;
                while (at < actual.Count && at < expected.Length && actual[at] == expected[at])
                {
                    at++;
                }

                string Show(IReadOnlyList<int> ids) =>
                    string.Join(" | ", ids.Skip(at).Take(4).Select(tokenizer.GetTokenText));
                differences.Add($"{text}\n      au token {at} : sentencepiece « {Show(expected)} », C# « {Show(actual)} »");
            }
        }

        return new Report(count, differences);
    }
}
