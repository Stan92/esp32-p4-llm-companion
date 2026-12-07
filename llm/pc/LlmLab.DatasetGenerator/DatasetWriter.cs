using System.Text;
using LlmLab.DatasetGenerator.Agent;

namespace LlmLab.DatasetGenerator;

/// <summary>Ce qui a été écrit : de quoi afficher un bilan et repérer un déséquilibre.</summary>
/// <param name="Lines">Nombre de lignes par part.</param>
/// <param name="DistinctInputs">Nombre d'entrées différentes par part.</param>
/// <param name="LinesByIntent">Nombre de lignes par intention et par part.</param>
/// <param name="DistinctOutputs">Nombre de phrases différentes, toutes parts confondues.</param>
public sealed record DatasetSummary(
    IReadOnlyDictionary<DatasetSplit, int> Lines,
    IReadOnlyDictionary<DatasetSplit, int> DistinctInputs,
    IReadOnlyDictionary<(string Intent, DatasetSplit Split), int> LinesByIntent,
    int DistinctOutputs);

/// <summary>Répartit les exemples dans <c>train.txt</c>, <c>val.txt</c> et <c>test.txt</c>.</summary>
public static class DatasetWriter
{
    /// <summary>Nom du fichier de chaque part.</summary>
    public static string FileNameOf(DatasetSplit split) => split switch
    {
        DatasetSplit.Train => "train.txt",
        DatasetSplit.Validation => "val.txt",
        _ => "test.txt",
    };

    /// <summary>Écrit les exemples (un par ligne) dans le dossier donné et renvoie le bilan.</summary>
    /// <param name="examples">Exemples à écrire.</param>
    /// <param name="directory">Dossier de sortie, créé au besoin. Les trois fichiers sont remplacés.</param>
    public static DatasetSummary Write(IEnumerable<Example> examples, string directory) =>
        // Module 2 : l'exemple est sa propre référence, et sa ligne est « entrée + phrase ».
        WriteCore([.. examples], example => example, example => example.ToLine(), directory);

    /// <summary>
    /// Même travail pour les exemples du mode agent (module 4). La répartition entre les trois
    /// fichiers se fait sur l'exemple « canonique » (toutes les valeurs dans l'entrée) : deux lignes
    /// qui portent les mêmes valeurs vont dans le même fichier, qu'elles passent par un outil ou non.
    /// </summary>
    public static DatasetSummary Write(IEnumerable<AgentExample> examples, string directory) =>
        WriteCore([.. examples], example => example.Canonical, example => example.ToLine(), directory);

    /// <summary>Le travail commun aux deux formats.</summary>
    /// <typeparam name="T">Type des exemples.</typeparam>
    /// <param name="all">Tous les exemples, dans l'ordre d'écriture.</param>
    /// <param name="canonicalOf">Donne l'exemple qui sert à répartir et à compter.</param>
    /// <param name="lineOf">Donne la ligne à écrire dans le fichier.</param>
    /// <param name="directory">Dossier de sortie.</param>
    private static DatasetSummary WriteCore<T>(
        List<T> all, Func<T, Example> canonicalOf, Func<T, string> lineOf, string directory)
    {
        Directory.CreateDirectory(directory);

        // On garde tout en mémoire (100 000 petites chaînes, c'est peu) : la répartition a besoin
        // de connaître toutes les entrées avant d'écrire la première ligne.
        IReadOnlyDictionary<string, DatasetSplit> plan = SplitPlanner.Plan(all.Select(canonicalOf));

        // UTF-8 SANS marque d'ordre d'octets (BOM) : ces trois octets invisibles en tête de fichier
        // deviendraient des tokens parasites à l'entraînement.
        var utf8NoBom = new UTF8Encoding(encoderShouldEmitUTF8Identifier: false);

        var writers = new Dictionary<DatasetSplit, StreamWriter>();
        var lines = new Dictionary<DatasetSplit, int>();
        var inputs = new Dictionary<DatasetSplit, HashSet<string>>();
        var linesByIntent = new Dictionary<(string, DatasetSplit), int>();
        var outputs = new HashSet<string>();

        try
        {
            foreach (DatasetSplit split in Enum.GetValues<DatasetSplit>())
            {
                // NewLine = "\n" : fins de ligne Linux, quel que soit le système. L'entraînement
                // se fait dans WSL ; un « \r » en fin de ligne serait appris comme un caractère.
                writers[split] = new StreamWriter(Path.Combine(directory, FileNameOf(split)), append: false, utf8NoBom)
                {
                    NewLine = "\n",
                };
                lines[split] = 0;
                inputs[split] = [];
            }

            foreach (T item in all)
            {
                Example example = canonicalOf(item);
                DatasetSplit split = plan[example.Input];
                writers[split].WriteLine(lineOf(item));

                lines[split]++;
                inputs[split].Add(example.Input);
                outputs.Add(example.Output);

                // GetValueOrDefault : 0 si la clé n'existe pas encore.
                var key = (example.Intent, split);
                linesByIntent[key] = linesByIntent.GetValueOrDefault(key) + 1;
            }
        }
        finally
        {
            // finally : les fichiers sont fermés même si une exception interrompt la génération.
            foreach (StreamWriter writer in writers.Values)
            {
                writer.Dispose();
            }
        }

        return new DatasetSummary(
            lines,
            inputs.ToDictionary(pair => pair.Key, pair => pair.Value.Count),
            linesByIntent,
            outputs.Count);
    }
}
