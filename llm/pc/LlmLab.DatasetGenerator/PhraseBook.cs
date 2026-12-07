namespace LlmLab.DatasetGenerator;

/// <summary>
/// Le recueil des gabarits de phrases, lu depuis les fichiers <c>Templates\&lt;intention&gt;.txt</c>.
/// </summary>
/// <remarks>
/// Format d'un fichier :
/// <code>
/// # Une ligne qui commence par # est un commentaire.
/// [pluie]
/// Il pleut : prends un parapluie !
/// {Pense à|N'oublie pas} ton parapluie, il pleut.
///
/// [froid]
/// Il fait &lt;TEMP_EXT&gt; : couvre-toi bien.
/// </code>
/// Une section <c>[nom]</c> regroupe les phrases d'une situation. Séparer les phrases du code
/// permet de les relire et de les corriger comme un simple texte.
/// </remarks>
public sealed class PhraseBook
{
    // Clé : (intention, situation). Valeur : les gabarits de cette section.
    private readonly Dictionary<(string Intent, string Situation), List<string>> _templates = [];

    /// <summary>Charge tous les fichiers <c>*.txt</c> d'un dossier ; le nom du fichier est le nom de l'intention.</summary>
    /// <exception cref="DirectoryNotFoundException">Le dossier n'existe pas.</exception>
    public static PhraseBook Load(string directory)
    {
        if (!Directory.Exists(directory))
        {
            throw new DirectoryNotFoundException($"Dossier de gabarits introuvable : {directory}");
        }

        var book = new PhraseBook();
        // Tri : l'ordre des fichiers ne doit pas dépendre du système, sinon la génération
        // ne serait plus reproductible d'une machine à l'autre.
        foreach (string path in Directory.GetFiles(directory, "*.txt").Order(StringComparer.Ordinal))
        {
            string intent = Path.GetFileNameWithoutExtension(path);
            book.AddFile(intent, File.ReadAllLines(path), path);
        }

        return book;
    }

    /// <summary>Ajoute le contenu d'un fichier de gabarits (aussi utilisé directement par les tests).</summary>
    /// <param name="intent">Nom de l'intention.</param>
    /// <param name="lines">Lignes du fichier.</param>
    /// <param name="source">Nom affiché dans les messages d'erreur.</param>
    /// <exception cref="FormatException">Phrase hors section, section en double ou gabarit mal formé.</exception>
    public void AddFile(string intent, IEnumerable<string> lines, string source = "(mémoire)")
    {
        List<string>? current = null;
        int lineNumber = 0;
        foreach (string rawLine in lines)
        {
            lineNumber++;
            string line = rawLine.Trim();
            if (line.Length == 0 || line.StartsWith('#'))
            {
                continue;
            }

            if (line.StartsWith('[') && line.EndsWith(']'))
            {
                string situation = line[1..^1].Trim();
                current = [];
                // TryAdd renvoie false si la clé existe déjà : section écrite deux fois.
                if (!_templates.TryAdd((intent, situation), current))
                {
                    throw new FormatException($"{source}, ligne {lineNumber} : section [{situation}] en double.");
                }

                continue;
            }

            if (current is null)
            {
                throw new FormatException($"{source}, ligne {lineNumber} : phrase avant toute section [nom].");
            }

            try
            {
                // Vérifie tout de suite les accolades : mieux vaut une erreur au chargement,
                // avec le numéro de ligne, qu'au milieu de la génération.
                Spintax.CountVariants(line);
            }
            catch (FormatException exception)
            {
                throw new FormatException($"{source}, ligne {lineNumber} : {exception.Message}", exception);
            }

            current.Add(line);
        }
    }

    /// <summary>Les situations disponibles pour une intention (noms des sections de son fichier).</summary>
    public IReadOnlyList<string> SituationsOf(string intent) =>
        [.. _templates.Keys.Where(key => key.Intent == intent).Select(key => key.Situation)];

    /// <summary>Les gabarits d'une situation.</summary>
    /// <exception cref="KeyNotFoundException">Aucune section de ce nom pour cette intention.</exception>
    public IReadOnlyList<string> TemplatesOf(string intent, string situation)
    {
        if (!_templates.TryGetValue((intent, situation), out List<string>? templates) || templates.Count == 0)
        {
            throw new KeyNotFoundException($"Aucun gabarit pour l'intention « {intent} », situation [{situation}].");
        }

        return templates;
    }

    /// <summary>Tire un gabarit au hasard pour une situation.</summary>
    public string Pick(string intent, string situation, Random random)
    {
        IReadOnlyList<string> templates = TemplatesOf(intent, situation);
        return templates[random.Next(templates.Count)];
    }
}
