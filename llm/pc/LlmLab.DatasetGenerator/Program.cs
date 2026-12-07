// LlmLab.DatasetGenerator — fabrique le jeu de données français du compagnon (module 2, étape 3).
//
// Usage (depuis llm\pc) :
//   dotnet run --project LlmLab.DatasetGenerator -- [-n lignes] [-s graine] [-o dossier] [-t gabarits]
//
//   -n  nombre de lignes à produire          (défaut 100000)
//   -s  graine du hasard                     (défaut 42 ; même graine = mêmes fichiers)
//   -o  dossier de sortie                    (défaut training\data\companion, ignoré par Git)
//   -t  dossier des gabarits de phrases      (défaut : le dossier Templates copié à côté du programme)
//   -f  format : simple (module 2, défaut) ou agent (module 4, avec appels d'outils)
//       En format agent, le dossier de sortie par défaut est training\data\companion-agent.
//
// Autre usage : contrôler le remplacement des marqueurs fait par la carte (module 3 bis, étape 4) :
//   dotnet run --project LlmLab.DatasetGenerator -- -c journal_de_la_carte.log
// Chaque ligne « MARQUEURS|entrée|phrase|phrase finale » du journal est refaite en C# et comparée.

using System.Globalization;
using System.Text;
using LlmLab.DatasetGenerator;
using LlmLab.DatasetGenerator.Agent;
using LlmLab.DatasetGenerator.Intents;

// Sans cette ligne, la console Windows peut afficher « Ã© » à la place de « é ».
Console.OutputEncoding = Encoding.UTF8;

// Mode contrôle : rien n'est généré, on compare la carte au PC puis on s'arrête.
// Code de sortie : 0 si tout concorde, 2 sinon (utilisable dans un script).
if (args.Length == 2 && args[0] == "-c")
{
    // Le journal de la carte est en UTF-8 ; File.ReadLines lit ligne par ligne sans tout charger.
    MarkerLogChecker.Report report = MarkerLogChecker.Check(File.ReadLines(args[1], Encoding.UTF8));
    Console.WriteLine($"Lignes MARQUEURS contrôlées : {report.Checked}");
    Console.WriteLine($"Désaccords carte / PC       : {report.Differences.Count}");
    foreach (string difference in report.Differences)
    {
        Console.WriteLine("  - " + difference);
    }

    return report.Checked > 0 && report.Differences.Count == 0 ? 0 : 2;
}

int count = 100_000;
int seed = 42;
string? outputDirectory = null;
bool agentFormat = false;
string templatesDirectory = Path.Combine(AppContext.BaseDirectory, "Templates");

try
{
    // Les options vont par paires : « -n 5000 ».
    for (int i = 0; i < args.Length; i += 2)
    {
        if (i + 1 >= args.Length)
        {
            throw new FormatException($"Valeur manquante après {args[i]}.");
        }

        string value = args[i + 1];
        switch (args[i])
        {
            case "-n": count = int.Parse(value, CultureInfo.InvariantCulture); break;
            case "-s": seed = int.Parse(value, CultureInfo.InvariantCulture); break;
            case "-o": outputDirectory = value; break;
            case "-t": templatesDirectory = value; break;
            case "-f":
                agentFormat = value switch
                {
                    "agent" => true,
                    "simple" => false,
                    _ => throw new FormatException("Le format (-f) vaut « simple » ou « agent »."),
                };
                break;
            default: throw new FormatException($"Option inconnue : {args[i]}");
        }
    }

    if (count <= 0)
    {
        throw new FormatException("Le nombre de lignes (-n) doit être positif.");
    }
}
catch (FormatException exception)
{
    Console.Error.WriteLine(exception.Message);
    Console.Error.WriteLine("Usage : LlmLab.DatasetGenerator [-n lignes] [-s graine] [-o dossier] [-t gabarits] [-f simple|agent]");
    return 1;
}

outputDirectory ??= Path.Combine(FindPcDirectory(), "training", "data", agentFormat ? "companion-agent" : "companion");

PhraseBook phrases = PhraseBook.Load(templatesDirectory);
// Le format agent couvre une intention de plus (aerer, qui enchaîne deux outils).
IReadOnlyList<IIntent> intents = agentFormat ? AgentRecipes.Intents : IntentCatalog.All;

// Contrôle AVANT de générer : chaque situation d'une intention doit avoir sa section de phrases,
// et aucune section ne doit être orpheline (faute de frappe dans un nom, par exemple).
List<string> problems = TemplateChecker.Check(intents, phrases);
if (problems.Count > 0)
{
    Console.Error.WriteLine("Gabarits incorrects :");
    foreach (string problem in problems)
    {
        Console.Error.WriteLine("  - " + problem);
    }

    return 1;
}

// Les deux formats partagent les intentions, les phrases et le bilan ; seule la fabrication
// des lignes diffère. « sampleOf » donne une ligne d'exemple pour l'affichage final.
DatasetSummary summary;
Func<Random, (string Intent, string Line)> sampleOf;
if (agentFormat)
{
    var agentBuilder = new AgentDatasetBuilder(AgentRecipes.All, phrases);
    summary = DatasetWriter.Write(agentBuilder.Generate(count, seed), outputDirectory);
    sampleOf = random =>
    {
        AgentExample example = agentBuilder.Next(random);
        return (example.Canonical.Intent, example.ToLine());
    };
}
else
{
    var builder = new DatasetBuilder(intents, phrases);
    summary = DatasetWriter.Write(builder.Generate(count, seed), outputDirectory);
    sampleOf = random =>
    {
        Example example = builder.Next(random);
        return (example.Intent, example.ToLine());
    };
}

// ---- Bilan ---------------------------------------------------------------------------
// Culture française pour l'affichage : « 100 000 » et non « 100,000 ».
var french = CultureInfo.GetCultureInfo("fr-FR");
Console.WriteLine($"Dossier          : {outputDirectory}");
Console.WriteLine($"Graine           : {seed}");
Console.WriteLine($"Gabarits         : {TemplateChecker.CountTemplates(intents, phrases)} phrases écrites, "
    + $"{TemplateChecker.CountVariants(intents, phrases).ToString("N0", french)} avec les variantes");
Console.WriteLine($"Phrases produites: {summary.DistinctOutputs.ToString("N0", french)} différentes");
Console.WriteLine();
Console.WriteLine("Fichier      Lignes   Entrées différentes");
foreach (DatasetSplit split in Enum.GetValues<DatasetSplit>())
{
    Console.WriteLine($"{DatasetWriter.FileNameOf(split),-10} {summary.Lines[split].ToString("N0", french),8}   "
        + $"{summary.DistinctInputs[split].ToString("N0", french),8}");
}

Console.WriteLine();
Console.WriteLine("Lignes par intention     train      val     test");
foreach (IIntent intent in intents)
{
    int train = summary.LinesByIntent.GetValueOrDefault((intent.Name, DatasetSplit.Train));
    int validation = summary.LinesByIntent.GetValueOrDefault((intent.Name, DatasetSplit.Validation));
    int test = summary.LinesByIntent.GetValueOrDefault((intent.Name, DatasetSplit.Test));
    // Une intention sans exemple de test ne pourrait pas être évaluée à l'étape 5 : on le signale.
    string warning = validation == 0 || test == 0 ? "   <-- part vide !" : string.Empty;
    Console.WriteLine($"{intent.Name,-20} {train.ToString("N0", french),8} {validation.ToString("N0", french),8} "
        + $"{test.ToString("N0", french),8}{warning}");
}

Console.WriteLine();
Console.WriteLine(agentFormat ? "Quelques exemples (trois par intention au plus) :" : "Un exemple par intention :");
var sampleRandom = new Random(seed);
var shown = new Dictionary<string, int>();
int wanted = agentFormat ? 3 : 1;
// En format agent, trois exemples par intention : on y voit les cas « sans outil », « un outil »…
for (int attempt = 0; attempt < 10_000 && shown.Values.Sum() < intents.Count * wanted; attempt++)
{
    (string intent, string line) = sampleOf(sampleRandom);
    int already = shown.GetValueOrDefault(intent);
    if (already < wanted)
    {
        shown[intent] = already + 1;
        Console.WriteLine("  " + line);
    }
}

return 0;

// Remonte depuis le dossier du programme jusqu'à celui qui contient LlmLab.slnx (llm\pc).
static string FindPcDirectory()
{
    var directory = new DirectoryInfo(AppContext.BaseDirectory);
    while (directory is not null && !File.Exists(Path.Combine(directory.FullName, "LlmLab.slnx")))
    {
        directory = directory.Parent;
    }

    return directory?.FullName ?? Directory.GetCurrentDirectory();
}
