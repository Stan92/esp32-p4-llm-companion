using System.Text;

namespace LlmLab.DatasetGenerator;

/// <summary>
/// Remplace les marqueurs d'une phrase du modèle par les vraies valeurs :
/// <c>Il fait &lt;TEMP&gt; ici.</c> devient « Il fait 22 degrés ici. ».
/// </summary>
/// <remarks>
/// C'est la dernière étape avant l'affichage. Le modèle n'écrit jamais de chiffre (module 2) :
/// il écrit un marqueur, et c'est le CODE qui met la valeur et accorde l'unité. Un code ne se
/// trompe pas sur un pluriel ; un micro-modèle, si.
/// <para>
/// Cette classe est aussi un GARDE-FOU : une phrase qui contient un chiffre, un marqueur inconnu
/// ou un marqueur sans valeur est refusée. Mieux vaut afficher une phrase de secours qu'une
/// phrase fausse.
/// </para>
/// <para>
/// Le firmware contient la traduction ligne à ligne de cette classe
/// (<c>firmware\companion\components\agents\MarkerFormatter.cpp</c>). Toute modification ici doit
/// être reportée là-bas ; <see cref="MarkerLogChecker"/> compare les deux.
/// </para>
/// </remarks>
public static class MarkerFormatter
{
    /// <summary>
    /// Espace insécable (U+00A0), placée entre le nombre et son unité : l'écran ne coupera jamais
    /// la ligne entre « 22 » et « degrés ».
    /// </summary>
    public const char NoBreakSpace = ' ';

    /// <summary>Nombre maximal de chiffres d'une valeur : au-delà, la valeur est jugée aberrante.</summary>
    private const int MaxDigits = 4;

    /// <summary>La règle d'écriture d'un marqueur.</summary>
    /// <param name="Marker">Nom du marqueur, sans les chevrons (ex. <c>TEMP_EXT</c>).</param>
    /// <param name="Singular">Unité quand la valeur vaut -1, 0 ou 1.</param>
    /// <param name="Plural">Unité dans les autres cas.</param>
    /// <param name="ZeroText">Texte complet quand la valeur vaut 0 (ex. « aucun Pomodoro »), ou <c>null</c>.</param>
    /// <param name="AllowNegative"><c>true</c> si une valeur négative a un sens (une température).</param>
    private readonly record struct Rule(string Marker, string Singular, string Plural, string? ZeroText, bool AllowNegative);

    // La table des règles : une ligne par marqueur. Pour ajouter un marqueur, ajouter une ligne
    // (ici ET dans le fichier C++).
    private static readonly Rule[] Rules =
    [
        new("TEMP", "degré", "degrés", null, AllowNegative: true),
        new("TEMP_EXT", "degré", "degrés", null, AllowNegative: true),
        new("TEMP_MIN", "degré", "degrés", null, AllowNegative: true),
        new("TEMP_MAX", "degré", "degrés", null, AllowNegative: true),
        new("RISQUE", "%", "%", null, AllowNegative: false),
        new("HUM", "%", "%", null, AllowNegative: false),
        new("MIN", "minute", "minutes", null, AllowNegative: false),
        new("PAUSE", "minute", "minutes", null, AllowNegative: false),
        new("POMODOROS", "Pomodoro", "Pomodoros", "aucun Pomodoro", AllowNegative: false),
    ];

    /// <summary>
    /// Remplace tous les marqueurs de <paramref name="phrase"/> par les valeurs de <paramref name="fields"/>.
    /// </summary>
    /// <param name="phrase">Phrase écrite par le modèle, marqueurs compris.</param>
    /// <param name="fields">Champs de l'entrée (voir <see cref="ExampleFormat.ParseInput"/>).</param>
    /// <param name="text">Phrase finale, prête à afficher ; vide si la phrase est refusée.</param>
    /// <param name="problem">Raison du refus ; vide si tout va bien.</param>
    /// <returns><c>true</c> si la phrase est acceptée.</returns>
    public static bool TryFormat(string phrase, IReadOnlyList<Field> fields, out string text, out string problem)
    {
        text = string.Empty;
        problem = string.Empty;
        var builder = new StringBuilder();

        int position = 0;
        while (position < phrase.Length)
        {
            char current = phrase[position];

            // Règle 1 : aucun chiffre. Le modèle n'en a jamais vu dans une phrase ; s'il en écrit
            // un, il l'a inventé. (Chiffres ASCII seulement : le C++ fait le même test.)
            if (char.IsAsciiDigit(current))
            {
                problem = "contient un chiffre";
                return false;
            }

            // Un « > » rencontré ici n'a pas de « < » devant lui.
            if (current == '>')
            {
                problem = "contient un chevron isolé";
                return false;
            }

            if (current != '<')
            {
                builder.Append(current);
                position++;
                continue;
            }

            // Un « < » : on cherche le « > » qui ferme le marqueur.
            int close = phrase.IndexOf('>', position + 1);
            if (close < 0)
            {
                problem = "contient un chevron isolé";
                return false;
            }

            // [a..b] : la tranche de a (compris) à b (non compris), ici le nom sans les chevrons.
            string name = phrase[(position + 1)..close];
            if (!IsMarkerName(name))
            {
                problem = $"contient un marqueur mal écrit : <{name}>";
                return false;
            }

            // Règle 2 : le marqueur doit être connu.
            Rule? rule = FindRule(name);
            if (rule is null)
            {
                problem = $"contient un marqueur inconnu : <{name}>";
                return false;
            }

            // Règle 3 : sa valeur doit être dans l'entrée. Le champ porte le nom du marqueur en
            // minuscules : <TEMP_EXT> lit le champ temp_ext.
            string? raw = FindValue(fields, name.ToLowerInvariant());
            if (raw is null)
            {
                problem = $"utilise <{name}>, dont la valeur manque dans l'entrée";
                return false;
            }

            if (!TryParseValue(raw, out int value) || (value < 0 && !rule.Value.AllowNegative))
            {
                problem = $"utilise <{name}>, dont la valeur « {raw} » n'est pas un nombre acceptable";
                return false;
            }

            string replacement = FormatValue(rule.Value, value);

            // « aucun Pomodoro » en début de phrase prend une majuscule : « Aucun Pomodoro. »
            if (char.IsAsciiLetterLower(replacement[0]) && IsSentenceStart(builder))
            {
                replacement = char.ToUpperInvariant(replacement[0]) + replacement[1..];
            }

            builder.Append(replacement);
            position = close + 1;
        }

        text = builder.ToString();
        return true;
    }

    /// <summary>
    /// Variante pratique : reçoit l'entrée complète (<c>&lt;intent=…;champ=valeur&gt;</c>) au lieu
    /// de la liste des champs. Une entrée mal formée donne un refus, pas une exception.
    /// </summary>
    public static bool TryFormat(string phrase, string input, out string text, out string problem)
    {
        try
        {
            (_, IReadOnlyList<Field> fields) = ExampleFormat.ParseInput(input);
            return TryFormat(phrase, fields, out text, out problem);
        }
        catch (FormatException)
        {
            text = string.Empty;
            problem = "entrée mal formée";
            return false;
        }
    }

    /// <summary>Écrit une valeur avec son unité accordée : « 1 degré », « 22 degrés », « aucun Pomodoro ».</summary>
    private static string FormatValue(Rule rule, int value)
    {
        if (value == 0 && rule.ZeroText is not null)
        {
            return rule.ZeroText;
        }

        // En français, l'unité reste au singulier tant que la valeur est strictement entre -2 et 2 :
        // « 0 degré », « 1 degré », « -1 degré », mais « 2 degrés » et « -3 degrés ».
        bool singular = value > -2 && value < 2;
        return value.ToString(System.Globalization.CultureInfo.InvariantCulture)
            + NoBreakSpace
            + (singular ? rule.Singular : rule.Plural);
    }

    /// <summary>Un nom de marqueur : une majuscule, puis des majuscules ou des « _ ».</summary>
    private static bool IsMarkerName(string name)
    {
        if (name.Length == 0 || !char.IsAsciiLetterUpper(name[0]))
        {
            return false;
        }

        foreach (char letter in name)
        {
            if (!char.IsAsciiLetterUpper(letter) && letter != '_')
            {
                return false;
            }
        }

        return true;
    }

    /// <summary>Cherche la règle d'un marqueur ; <c>null</c> s'il est inconnu.</summary>
    private static Rule? FindRule(string name)
    {
        foreach (Rule rule in Rules)
        {
            if (rule.Marker == name)
            {
                return rule;
            }
        }

        return null;
    }

    /// <summary>Cherche la valeur d'un champ ; <c>null</c> s'il est absent.</summary>
    private static string? FindValue(IReadOnlyList<Field> fields, string fieldName)
    {
        foreach (Field field in fields)
        {
            if (field.Name == fieldName)
            {
                return field.Value;
            }
        }

        return null;
    }

    /// <summary>
    /// Lit un entier écrit simplement : un « - » facultatif, puis 1 à 4 chiffres. Volontairement
    /// plus strict que <c>int.Parse</c> (pas d'espace, pas de « + ») pour que le C++ fasse
    /// exactement pareil.
    /// </summary>
    private static bool TryParseValue(string raw, out int value)
    {
        value = 0;
        bool negative = raw.StartsWith('-');
        int start = negative ? 1 : 0;
        int digits = raw.Length - start;
        if (digits < 1 || digits > MaxDigits)
        {
            return false;
        }

        for (int i = start; i < raw.Length; i++)
        {
            if (!char.IsAsciiDigit(raw[i]))
            {
                return false;
            }

            // '7' - '0' = 7 : la position du caractère par rapport à '0' donne le chiffre.
            value = value * 10 + (raw[i] - '0');
        }

        if (negative)
        {
            value = -value;
        }

        return true;
    }

    /// <summary>
    /// Sommes-nous au début d'une phrase ? Oui si rien n'est encore écrit, ou si le dernier
    /// caractère écrit (espaces ignorées) est un point, un « ! » ou un « ? ».
    /// </summary>
    private static bool IsSentenceStart(StringBuilder written)
    {
        for (int i = written.Length - 1; i >= 0; i--)
        {
            char letter = written[i];
            if (letter == ' ')
            {
                continue;
            }

            return letter is '.' or '!' or '?';
        }

        return true;
    }
}
