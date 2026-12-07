using System.Text;

namespace LlmLab.DatasetGenerator.Agent;

/// <summary>Un appel d'outil écrit par le modèle : un nom et, parfois, un argument.</summary>
/// <param name="Name">Nom de l'outil, ex. <c>start_pomodoro</c>.</param>
/// <param name="Argument">Argument entre les parenthèses, ex. <c>25</c> ; vide s'il n'y en a pas.</param>
public sealed record ToolCall(string Name, string Argument)
{
    /// <summary>Le texte tel que le modèle l'écrit : <c>start_pomodoro(25)</c> ou <c>get_weather()</c>.</summary>
    public override string ToString() => $"{Name}({Argument})";
}

/// <summary>Un tour d'outil complet : l'appel écrit par le modèle, et le résultat rendu par le code.</summary>
/// <param name="Call">L'appel.</param>
/// <param name="Result">Le résultat, sans balise : <c>meteo=pluie;temp_ext=9</c>, ou <c>ok</c>.</param>
public sealed record ToolTurn(ToolCall Call, string Result);

/// <summary>
/// Le format texte d'un échange entre le modèle et ses outils (module 4). C'est le CONTRAT
/// entre le générateur de données, l'orchestrateur C# et, plus tard, le firmware.
/// </summary>
/// <remarks>
/// Une ligne complète, telle que le modèle la voit à l'entraînement :
/// <code>
/// &lt;intent=sortie&gt;&lt;call&gt;get_weather()&lt;result&gt;meteo=pluie;temp_ext=9&gt; Il pleut et il fait &lt;TEMP_EXT&gt; : prends ton parapluie !
/// </code>
/// Elle se lit comme une conversation à deux voix dans un seul flux de texte :
/// <list type="number">
/// <item>le CODE écrit la demande : <c>&lt;intent=sortie&gt;</c> ;</item>
/// <item>le MODÈLE écrit l'appel : <c>&lt;call&gt;get_weather()</c>, puis <c>&lt;result&gt;</c> pour dire « j'attends la réponse » ;</item>
/// <item>le CODE exécute l'outil et écrit son résultat : <c>meteo=pluie;temp_ext=9&gt;</c> ;</item>
/// <item>le MODÈLE écrit la phrase finale.</item>
/// </list>
/// Il n'y a AUCUNE espace autour des balises : chaque morceau de texte entre deux balises est
/// découpé en tokens séparément, et une espace collée à une balise compliquerait ce découpage.
/// <para>
/// Sans appel d'outil, la ligne est exactement celle du module 2 :
/// <c>&lt;intent=sortie;meteo=pluie;temp_ext=9&gt; Il pleut…</c>
/// </para>
/// </remarks>
public static class AgentFormat
{
    /// <summary>Balise qui ouvre un appel d'outil. Un SEUL token dans le vocabulaire (symbole réservé).</summary>
    public const string CallTag = "<call>";

    /// <summary>
    /// Balise qui ouvre un résultat d'outil. C'est le modèle qui l'écrit, à la fin de son appel :
    /// elle sert de signal « à toi, le code ». Un SEUL token elle aussi.
    /// </summary>
    public const string ResultTag = "<result>";

    /// <summary>Caractère qui ferme un résultat (le même que celui qui ferme la demande).</summary>
    public const char ResultEnd = '>';

    /// <summary>Résultat d'un outil qui agit sans rien renvoyer d'utile (ex. éteindre une lampe).</summary>
    public const string OkResult = "ok";

    /// <summary>Écrit le résultat d'un outil à partir de champs : <c>meteo=pluie;temp_ext=9</c>, ou <c>ok</c> s'il n'y en a aucun.</summary>
    public static string FormatResult(IReadOnlyList<Field> fields) =>
        fields.Count == 0 ? OkResult : string.Join(';', fields.Select(field => $"{field.Name}={field.Value}"));

    /// <summary>L'opération inverse de <see cref="FormatResult"/>. <c>ok</c> donne une liste vide.</summary>
    /// <exception cref="FormatException">Le texte n'est ni <c>ok</c> ni une suite de <c>champ=valeur</c>.</exception>
    public static IReadOnlyList<Field> ParseResult(string result)
    {
        if (result == OkResult)
        {
            return [];
        }

        var fields = new List<Field>();
        foreach (string part in result.Split(';'))
        {
            int equals = part.IndexOf('=');
            if (equals <= 0 || equals == part.Length - 1)
            {
                throw new FormatException($"Résultat d'outil mal formé : « {result} ».");
            }

            fields.Add(new Field(part[..equals], part[(equals + 1)..]));
        }

        return fields;
    }

    /// <summary>
    /// Lit un appel écrit par le modèle : <c>start_pomodoro(25)</c> donne (<c>start_pomodoro</c>, <c>25</c>).
    /// Renvoie <c>null</c> si le texte n'a pas cette forme.
    /// </summary>
    public static ToolCall? ParseCall(string text)
    {
        int open = text.IndexOf('(');
        if (open <= 0 || !text.EndsWith(')'))
        {
            return null;
        }

        // [(open + 1)..^1] : ce qui se trouve entre « ( » et le « ) » final.
        return new ToolCall(text[..open], text[(open + 1)..^1]);
    }

    /// <summary>Assemble une ligne complète : la demande, les tours d'outils, une espace, la phrase.</summary>
    public static string FormatLine(string request, IReadOnlyList<ToolTurn> turns, string output)
    {
        var builder = new StringBuilder(request);
        foreach (ToolTurn turn in turns)
        {
            builder.Append(CallTag).Append(turn.Call).Append(ResultTag).Append(turn.Result).Append(ResultEnd);
        }

        return builder.Append(' ').Append(output).ToString();
    }

    /// <summary>
    /// Redécoupe une ligne complète en ses morceaux. Sert aux tests et au banc d'évaluation.
    /// </summary>
    /// <exception cref="FormatException">La ligne n'a pas la forme attendue.</exception>
    public static (string Request, IReadOnlyList<ToolTurn> Turns, string Output) ParseLine(string line)
    {
        // La demande va du début jusqu'au premier « > ».
        int requestEnd = line.IndexOf('>');
        if (requestEnd < 0)
        {
            throw new FormatException($"Ligne sans demande : « {line} ».");
        }

        string request = line[..(requestEnd + 1)];
        int position = requestEnd + 1;
        var turns = new List<ToolTurn>();

        // Tant que la suite commence par <call>, on lit un tour : <call>appel<result>résultat>
        while (line.AsSpan(position).StartsWith(CallTag))
        {
            int callStart = position + CallTag.Length;
            int resultTag = line.IndexOf(ResultTag, callStart, StringComparison.Ordinal);
            int resultStart = resultTag + ResultTag.Length;
            int resultEnd = resultTag < 0 ? -1 : line.IndexOf(ResultEnd, resultStart);
            ToolCall? call = resultTag < 0 ? null : ParseCall(line[callStart..resultTag]);
            if (call is null || resultEnd < 0)
            {
                throw new FormatException($"Tour d'outil mal formé dans « {line} ».");
            }

            turns.Add(new ToolTurn(call, line[resultStart..resultEnd]));
            position = resultEnd + 1;
        }

        if (position >= line.Length || line[position] != ' ')
        {
            throw new FormatException($"Phrase finale absente dans « {line} ».");
        }

        return (request, turns, line[(position + 1)..]);
    }
}
