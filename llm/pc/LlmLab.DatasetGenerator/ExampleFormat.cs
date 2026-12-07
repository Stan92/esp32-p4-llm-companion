using System.Text;

namespace LlmLab.DatasetGenerator;

/// <summary>
/// Le format texte de l'entrée structurée. Le firmware C++ devra produire EXACTEMENT
/// la même chaîne : c'est le contrat entre le code et le modèle.
/// </summary>
public static class ExampleFormat
{
    /// <summary>
    /// Construit l'entrée : <c>&lt;intent=nom;champ1=valeur1;champ2=valeur2&gt;</c>.
    /// </summary>
    /// <param name="intent">Nom de l'intention.</param>
    /// <param name="fields">Champs, écrits dans l'ordre reçu.</param>
    /// <exception cref="ArgumentException">Un nom ou une valeur contient un caractère réservé au format.</exception>
    public static string FormatInput(string intent, IReadOnlyList<Field> fields)
    {
        EnsureSafe(intent, nameof(intent));

        // StringBuilder : comme en C# classique, évite de créer une chaîne à chaque « + ».
        var builder = new StringBuilder();
        builder.Append("<intent=").Append(intent);
        foreach (Field field in fields)
        {
            EnsureSafe(field.Name, nameof(fields));
            EnsureSafe(field.Value, nameof(fields));
            builder.Append(';').Append(field.Name).Append('=').Append(field.Value);
        }

        builder.Append('>');
        return builder.ToString();
    }

    /// <summary>
    /// L'opération inverse de <see cref="FormatInput"/> : retrouve l'intention et les champs.
    /// </summary>
    /// <param name="input">Entrée complète, chevrons compris.</param>
    /// <exception cref="FormatException">Le texte n'a pas la forme <c>&lt;intent=nom;champ=valeur&gt;</c>.</exception>
    public static (string Intent, IReadOnlyList<Field> Fields) ParseInput(string input)
    {
        const string prefix = "<intent=";
        if (!input.StartsWith(prefix, StringComparison.Ordinal) || !input.EndsWith('>'))
        {
            throw new FormatException($"Entrée mal formée : « {input} ».");
        }

        // [prefix.Length..^1] : du premier caractère après « <intent= » jusqu'à l'avant-dernier.
        string[] parts = input[prefix.Length..^1].Split(';');
        var fields = new List<Field>();
        foreach (string part in parts.Skip(1))
        {
            int equals = part.IndexOf('=');
            if (equals <= 0 || equals == part.Length - 1)
            {
                throw new FormatException($"Champ mal formé « {part} » dans « {input} ».");
            }

            fields.Add(new Field(part[..equals], part[(equals + 1)..]));
        }

        if (parts[0].Length == 0)
        {
            throw new FormatException($"Intention vide dans « {input} ».");
        }

        return (parts[0], fields);
    }

    /// <summary>
    /// Refuse les caractères qui serviraient de séparateurs : sans ce garde-fou, une valeur
    /// contenant « ; » fabriquerait un faux champ sans qu'on s'en aperçoive.
    /// </summary>
    private static void EnsureSafe(string text, string parameterName)
    {
        if (text.Length == 0 || text.AsSpan().IndexOfAny("<>;= \t\r\n") >= 0)
        {
            throw new ArgumentException($"Texte vide ou contenant un caractère réservé : « {text} ».", parameterName);
        }
    }
}
