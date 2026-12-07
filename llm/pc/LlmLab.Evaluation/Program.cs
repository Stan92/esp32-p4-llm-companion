// LlmLab.Evaluation — banc d'évaluation d'un modèle du compagnon (module 2, étape 5).
//
// Usage (depuis llm\pc) :
//   dotnet run -c Release --project LlmLab.Evaluation -- -m models/<nom>/<nom>.bin
//   (<nom> : un modèle entraîné sur le corpus simple, sans appels d'outils)
//
//   -m <fichier>   modèle à évaluer (obligatoire)
//   -z <fichier>   tokenizer (défaut : tok512.bin dans le dossier du modèle)
//   -d <fichier>   jeu de test (défaut : training\data\companion\test.txt)
//   -t <nombre>    température (défaut : 0 = toujours le token le plus probable)
//   -p <nombre>    top-p (défaut : 0.9 ; sans effet à température 0)
//   -s <entier>    graine du hasard (défaut : 1 ; sans effet à température 0)
//   -r <entier>    réponses demandées par entrée (défaut : 1 ; utile si température > 0)
//   -n <entier>    longueur maximale d'une réponse, en tokens (défaut : 96)
//   -x <version>   MatMul : scalar (référence) ou simd (plus rapide) (défaut : scalar)
//   -e <entier>    nombre d'erreurs détaillées à afficher (défaut : 15)
//
// Banc du mode agent (module 4) : la boucle complète avec de faux outils.
//   dotnet run -c Release --project LlmLab.Evaluation -- -f agent -m models/companion-v2-final/companion-v2-final.bin -x simd
//   -f agent       format agent (jeu de test par défaut : training\data\companion-agent\test.txt)
//   -g <réglage>   décodage contraint : none (aucun), digits (défaut : appels valides, argument libre)
//                  ou exact (l'argument est imposé par la demande)
//
// Contrôle carte / PC de l'agent (module 5) : rejoue en C# chaque ligne AGENT| d'un journal de la carte.
//   dotnet run -c Release --project LlmLab.Evaluation -- -c sortie.log -m models/companion-v2-final-q8/companion-v2-final-q8.bin
//   (le MÊME modèle que celui flashé sur la carte ; température 0, grammaire exacte, comme la carte)
//
// Autre usage (module 4, étape 5) : vérifier que le C# découpe les lignes du mode agent en
// tokens exactement comme sentencepiece l'a fait à l'entraînement :
//   dotnet run --project LlmLab.Evaluation -- -k models/companion-v2-agent-mask/tokcheck.tsv -z models/companion-v2-agent-mask/tok512.bin
//
// Code de sortie : 0 si au moins 95 % des réponses sont valides (critère du module 2), 2 sinon.

using System.Diagnostics;
using System.Globalization;
using System.Text;
using LlmLab.Agent;
using LlmLab.DatasetGenerator;
using LlmLab.DatasetGenerator.Agent;
using LlmLab.DatasetGenerator.Intents;
using LlmLab.Evaluation;
using LlmLab.Inference;
using LlmLab.Tokenizer;

Console.OutputEncoding = Encoding.UTF8;

const double RequiredValidShare = 0.95;

string? modelPath = null;
string? tokenizerPath = null;
string? testPath = null;
string? tokenCheckPath = null;
string? boardLogPath = null;
bool agentFormat = false;
string grammarMode = "digits";
float temperature = 0f;
float topP = 0.9f;
ulong seed = 1;
int repetitions = 1;
int maxNewTokens = 96;
int shownErrors = 15;
MatMulKind matMulKind = MatMulKind.Scalar;

try
{
    for (int i = 0; i < args.Length; i += 2)
    {
        if (i + 1 >= args.Length)
        {
            throw new FormatException($"Valeur manquante après {args[i]}.");
        }

        string value = args[i + 1];
        switch (args[i])
        {
            case "-m": modelPath = value; break;
            case "-z": tokenizerPath = value; break;
            case "-d": testPath = value; break;
            case "-k": tokenCheckPath = value; break;
            case "-c": boardLogPath = value; break;
            case "-f":
                agentFormat = value switch
                {
                    "agent" => true,
                    "simple" => false,
                    _ => throw new FormatException("-f attend « simple » ou « agent »."),
                };
                break;
            case "-g":
                grammarMode = value is "none" or "digits" or "exact"
                    ? value
                    : throw new FormatException("-g attend « none », « digits » ou « exact ».");
                break;
            case "-t": temperature = float.Parse(value, CultureInfo.InvariantCulture); break;
            case "-p": topP = float.Parse(value, CultureInfo.InvariantCulture); break;
            case "-s": seed = ulong.Parse(value, CultureInfo.InvariantCulture); break;
            case "-r": repetitions = int.Parse(value, CultureInfo.InvariantCulture); break;
            case "-n": maxNewTokens = int.Parse(value, CultureInfo.InvariantCulture); break;
            case "-e": shownErrors = int.Parse(value, CultureInfo.InvariantCulture); break;
            case "-x":
                matMulKind = value.ToLowerInvariant() switch
                {
                    "scalar" => MatMulKind.Scalar,
                    "simd" => MatMulKind.Simd,
                    _ => throw new FormatException("-x attend « scalar » ou « simd »."),
                };
                break;
            default: throw new FormatException($"Option inconnue : {args[i]}");
        }
    }

    if (modelPath is null && tokenCheckPath is null)
    {
        throw new FormatException("Le modèle (-m) est obligatoire.");
    }

    if (temperature < 0f || topP < 0f || topP > 1f || repetitions <= 0 || maxNewTokens <= 0 || shownErrors < 0)
    {
        throw new FormatException("Valeur d'option hors limites.");
    }
}
catch (FormatException exception)
{
    Console.Error.WriteLine(exception.Message);
    Console.Error.WriteLine("Usage : LlmLab.Evaluation -m modèle [-z tokenizer] [-d test.txt] [-t température] "
        + "[-p top-p] [-s graine] [-r répétitions] [-n tokens] [-x scalar|simd] [-e erreurs]");
    return 1;
}

// ---- Mode « contrôle du découpage » : pas de modèle, seulement le tokenizer --------------
if (tokenCheckPath is not null)
{
    tokenizerPath ??= Path.Combine(Path.GetDirectoryName(Path.GetFullPath(tokenCheckPath))!, "tok512.bin");
    // La taille du vocabulaire n'est pas écrite dans le fichier du tokenizer : c'est celle
    // du modèle. Sans modèle sous la main, on prend la taille du projet, 512.
    BpeTokenizer checkTokenizer = BpeTokenizer.Load(tokenizerPath, 512);
    AgentTokenization.Report check = AgentTokenization.Check(checkTokenizer, File.ReadLines(tokenCheckPath, Encoding.UTF8));
    Console.WriteLine($"Balises            : <call> = token {checkTokenizer.FindToken("<call>")}, <result> = token {checkTokenizer.FindToken("<result>")}");
    Console.WriteLine($"Lignes comparées   : {check.Lines}");
    Console.WriteLine($"Découpages différents : {check.Differences.Count}");
    foreach (string difference in check.Differences.Take(10))
    {
        Console.WriteLine("  - " + difference);
    }

    return check.Lines > 0 && check.Differences.Count == 0 ? 0 : 2;
}

tokenizerPath ??= Path.Combine(Path.GetDirectoryName(Path.GetFullPath(modelPath!))!, "tok512.bin");
testPath ??= Path.Combine(FindPcDirectory(), "training", "data", agentFormat ? "companion-agent" : "companion", "test.txt");

foreach (string path in boardLogPath is null ? new[] { modelPath!, tokenizerPath, testPath } : [modelPath!, tokenizerPath])
{
    if (!File.Exists(path))
    {
        Console.Error.WriteLine($"Fichier introuvable : {path}");
        return 1;
    }
}

// ---- Préparation -----------------------------------------------------------------------
// ModelLoader reconnaît seul un modèle float ou int8.
ITransformer transformer = ModelLoader.Load(modelPath!, matMulKind);
BpeTokenizer tokenizer = BpeTokenizer.Load(tokenizerPath, transformer.Config.VocabSize);
var sampler = new Sampler(transformer.Config.VocabSize, temperature, topP, seed);

// ---- Contrôle carte / PC de l'agent --------------------------------------------------------
if (boardLogPath is not null)
{
    if (!File.Exists(boardLogPath))
    {
        Console.Error.WriteLine($"Fichier introuvable : {boardLogPath}");
        return 1;
    }

    IReadOnlyList<IIntent> boardIntents = AgentRecipes.Intents;
    PhraseBook boardPhrases = PhraseBook.Load(Path.Combine(AppContext.BaseDirectory, "Templates"));
    var boardJudge = new ResponseJudge(boardIntents, new PhraseIndex(boardIntents, boardPhrases));

    // Mêmes réglages que la carte : température 0 et arguments imposés par la demande.
    var boardSession = new ModelSession(
        transformer, tokenizer, new Sampler(transformer.Config.VocabSize, temperature: 0f),
        new CallGrammar(tokenizer, ToolCatalog.All, exactArguments: true));

    AgentLogChecker.Report board = AgentLogChecker.Check(File.ReadLines(boardLogPath, Encoding.UTF8), boardSession, boardJudge);
    Console.WriteLine($"Modèle                          : {Path.GetFileName(modelPath)}");
    Console.WriteLine($"Échanges contrôlés              : {board.Lines}");
    Console.WriteLine($"Mêmes outils, mêmes arguments   : {board.SameTools}");
    Console.WriteLine($"Phrase identique                : {board.SamePhrase}");
    Console.WriteLine($"Phrase différente mais valide   : {board.DifferentButValid}");
    Console.WriteLine($"Texte final identique           : {board.SameFinalText}");
    Console.WriteLine($"Anomalies                       : {board.Problems.Count}");
    foreach (string problem in board.Problems)
    {
        Console.WriteLine("  - " + problem);
    }

    return board.Passed ? 0 : 2;
}

// ---- Banc du mode agent ------------------------------------------------------------------
if (agentFormat)
{
    IReadOnlyList<IIntent> agentIntents = AgentRecipes.Intents;
    PhraseBook agentPhrases = PhraseBook.Load(Path.Combine(AppContext.BaseDirectory, "Templates"));
    var agentJudge = new ResponseJudge(agentIntents, new PhraseIndex(agentIntents, agentPhrases));

    // La grammaire se branche sur la session ; « none » la laisse de côté pour mesurer ce que
    // le modèle écrit de lui-même.
    ITokenConstraint? constraint = grammarMode == "none"
        ? null
        : new CallGrammar(tokenizer, ToolCatalog.All, exactArguments: grammarMode == "exact");
    var session = new ModelSession(transformer, tokenizer, sampler, constraint);

    IReadOnlyList<AgentCase> cases = AgentBench.ReadCases(File.ReadLines(testPath));
    Console.WriteLine($"Modèle      : {Path.GetFileName(modelPath)} "
        + $"(dim {transformer.Config.Dim}, {transformer.Config.LayerCount} couches, "
        + $"{(transformer is QuantizedTransformer q ? $"int8, groupes de {q.GroupSize}" : "float32")})");
    Console.WriteLine($"Jeu de test : {Path.GetFileName(testPath)}, {cases.Count} cas différents");
    Console.WriteLine($"Réglages    : température {temperature.ToString(CultureInfo.InvariantCulture)}, "
        + $"top-p {topP.ToString(CultureInfo.InvariantCulture)}, graine {seed}, grammaire {grammarMode}, MatMul {matMulKind}");
    Console.WriteLine();

    var agentWatch = Stopwatch.StartNew();
    var agentResults = new List<AgentCaseResult>();
    long modelCalls = 0;
    for (int repetition = 0; repetition < repetitions; repetition++)
    {
        foreach (AgentCase agentCase in cases)
        {
            agentResults.Add(AgentBench.Evaluate(agentCase, session, agentJudge, maxNewTokens));
            modelCalls += session.ModelCalls;
            if (agentResults.Count % 50 == 0)
            {
                Console.Write($"\r{agentResults.Count} / {cases.Count * repetitions}");
            }
        }
    }

    Console.WriteLine($"\r{agentResults.Count} / {cases.Count * repetitions}");
    Console.WriteLine();
    bool agentPassed = AgentBench.PrintReport(agentResults, shownErrors);
    Console.WriteLine($"Durée       : {agentWatch.Elapsed.TotalSeconds.ToString("F1", CultureInfo.GetCultureInfo("fr-FR"))} s, "
        + $"{(modelCalls / (double)agentResults.Count).ToString("F1", CultureInfo.GetCultureInfo("fr-FR"))} appels au modèle par demande");
    return agentPassed ? 0 : 2;
}

var generator = new ModelResponseGenerator(transformer, tokenizer, sampler, maxNewTokens);

IReadOnlyList<IIntent> intents = IntentCatalog.All;
PhraseBook phrases = PhraseBook.Load(Path.Combine(AppContext.BaseDirectory, "Templates"));
var judge = new ResponseJudge(intents, new PhraseIndex(intents, phrases));

IReadOnlyList<string> inputs = Evaluator.ReadDistinctInputs(File.ReadLines(testPath));

var french = CultureInfo.GetCultureInfo("fr-FR");
Console.WriteLine($"Modèle      : {Path.GetFileName(modelPath)} "
    + $"(dim {transformer.Config.Dim}, {transformer.Config.LayerCount} couches, "
    + $"{(transformer is QuantizedTransformer quantized ? $"int8, groupes de {quantized.GroupSize}" : "float32")})");
Console.WriteLine($"Jeu de test : {Path.GetFileName(testPath)}, {inputs.Count.ToString("N0", french)} entrées différentes");
Console.WriteLine($"Réglages    : température {temperature.ToString(CultureInfo.InvariantCulture)}, "
    + $"top-p {topP.ToString(CultureInfo.InvariantCulture)}, graine {seed}, {repetitions} réponse(s) par entrée, MatMul {matMulKind}");
Console.WriteLine();

// ---- Évaluation ------------------------------------------------------------------------
var stopwatch = Stopwatch.StartNew();
EvaluationReport report = Evaluator.Run(inputs, generator, judge, repetitions, done =>
{
    // « \r » ramène le curseur en début de ligne : le compteur se réécrit sur place.
    if (done % 50 == 0 || done == inputs.Count)
    {
        Console.Write($"\r{done} / {inputs.Count}");
    }
});
stopwatch.Stop();
Console.WriteLine();
Console.WriteLine();

// ---- Rapport ---------------------------------------------------------------------------
Console.WriteLine("Verdict                 Réponses      Part");
PrintVerdict("Valide", Verdict.Valid);
PrintVerdict("Mauvaise situation", Verdict.WrongSituation);
PrintVerdict("Phrase inconnue", Verdict.UnknownPhrase);
PrintVerdict("Forme incorrecte", Verdict.InvalidFormat);
Console.WriteLine();

Console.WriteLine("Intention            Réponses   Valides      Part");
foreach (var group in report.ByIntent())
{
    int valid = group.Count(result => result.Judgment.Verdict == Verdict.Valid);
    Console.WriteLine($"{group.Key,-20} {group.Count(),8} {valid,9} {(valid / (double)group.Count()).ToString("P1", french),9}");
}

Console.WriteLine();
Console.WriteLine("Situations en dessous de 100 % :");
bool anyWeakSituation = false;
foreach (var group in report.BySituation())
{
    int valid = group.Count(result => result.Judgment.Verdict == Verdict.Valid);
    if (valid < group.Count())
    {
        anyWeakSituation = true;
        Console.WriteLine($"  {group.Key.Intent + " [" + group.Key.Situation + "]",-34} {valid,4} / {group.Count(),-4} "
            + $"{(valid / (double)group.Count()).ToString("P0", french),6}");
    }
}

if (!anyWeakSituation)
{
    Console.WriteLine("  aucune");
}

List<EvaluationResult> errors = [.. report.Results.Where(result => result.Judgment.Verdict != Verdict.Valid)];
if (errors.Count > 0 && shownErrors > 0)
{
    Console.WriteLine();
    Console.WriteLine($"Erreurs ({Math.Min(shownErrors, errors.Count)} sur {errors.Count}) :");
    foreach (EvaluationResult error in errors.Take(shownErrors))
    {
        Console.WriteLine($"  {error.Input} {error.Response.Text}");
        Console.WriteLine($"      attendu [{error.Judgment.ExpectedSituation}] : {error.Judgment.Detail}");
    }
}

Console.WriteLine();
double seconds = stopwatch.Elapsed.TotalSeconds;
Console.WriteLine($"Durée       : {seconds.ToString("F1", french)} s, "
    + $"{(report.GeneratedTokens / (double)report.Total).ToString("F1", french)} tokens écrits par réponse");
bool passed = report.ValidShare >= RequiredValidShare;
Console.WriteLine($"Résultat    : {report.ValidShare.ToString("P1", french)} de réponses valides, "
    + $"critère de {RequiredValidShare.ToString("P0", french)} {(passed ? "ATTEINT" : "NON ATTEINT")}");

return passed ? 0 : 2;

// Fonction locale : elle voit les variables du programme (report, french).
void PrintVerdict(string label, Verdict verdict)
{
    int count = report.Count(verdict);
    double share = report.Total == 0 ? 0 : count / (double)report.Total;
    Console.WriteLine($"{label,-22} {count,9} {share.ToString("P1", french),9}");
}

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
