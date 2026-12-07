namespace LlmLab.DatasetGenerator;

/// <summary>
/// Un champ de l'entrée structurée : un nom et une valeur, par exemple <c>temp_ext</c> = <c>9</c>.
/// </summary>
/// <remarks>
/// « readonly record struct » : un petit type valeur immuable, avec égalité et ToString générés
/// par le compilateur. Idéal pour un simple couple de données.
/// </remarks>
/// <param name="Name">Nom du champ, en minuscules (ex. <c>temp_ext</c>).</param>
/// <param name="Value">Valeur, déjà convertie en texte (ex. <c>9</c> ou <c>pluie</c>).</param>
public readonly record struct Field(string Name, string Value)
{
    /// <summary>Crée un champ à partir d'un entier (écrit sans séparateur de milliers ni décimales).</summary>
    public Field(string name, int value)
        : this(name, value.ToString(System.Globalization.CultureInfo.InvariantCulture))
    {
    }

    /// <summary>
    /// Le marqueur qui correspond à ce champ dans une phrase : le nom en majuscules entre chevrons.
    /// Exemple : le champ <c>temp_ext</c> donne le marqueur <c>&lt;TEMP_EXT&gt;</c>.
    /// </summary>
    public string Marker => "<" + Name.ToUpperInvariant() + ">";
}

/// <summary>Lecture d'un champ par son nom dans une liste de champs.</summary>
/// <remarks>
/// Méthodes d'extension : elles s'appellent comme des méthodes de la liste
/// (<c>fields.Int("temp")</c>) sans modifier le type <c>IReadOnlyList</c>.
/// </remarks>
public static class FieldListExtensions
{
    /// <summary>Valeur texte du champ <paramref name="name"/>.</summary>
    /// <exception cref="KeyNotFoundException">Aucun champ de ce nom.</exception>
    public static string Text(this IReadOnlyList<Field> fields, string name)
    {
        foreach (Field field in fields)
        {
            if (field.Name == name)
            {
                return field.Value;
            }
        }

        throw new KeyNotFoundException($"Champ « {name} » absent.");
    }

    /// <summary>Valeur entière du champ <paramref name="name"/>.</summary>
    /// <exception cref="KeyNotFoundException">Aucun champ de ce nom.</exception>
    /// <exception cref="FormatException">La valeur n'est pas un entier.</exception>
    public static int Int(this IReadOnlyList<Field> fields, string name) =>
        int.Parse(fields.Text(name), System.Globalization.CultureInfo.InvariantCulture);
}
