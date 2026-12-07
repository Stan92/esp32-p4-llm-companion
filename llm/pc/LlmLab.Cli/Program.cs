// =====================================================================================
// LlmLab.Cli — programme de test du module 1
// =====================================================================================
// Étape 1 : lit l'en-tête du modèle et affiche sa configuration.
// Étape 5 : exécute le forward pass et affiche les tokens suivants les plus probables.
// Étape 6 : génère un texte, affiché au fur et à mesure.
// Étape 7 : mesure la vitesse (tokens par seconde) et compare MatMul scalaire et SIMD.
//
// Usage :  dotnet run --project LlmLab.Cli -- [options]
//
//   -m <fichier>   modèle (défaut : models/stories260K.bin à côté de LlmLab.slnx)
//   -z <fichier>   tokenizer (défaut : tok512.bin dans le dossier du modèle)
//   -i <texte>     texte de départ (défaut : « Once upon a time »)
//   -t <nombre>    température : 0 = toujours le token le plus probable (défaut : 1.0)
//   -p <nombre>    top-p, entre 0 et 1 ; 1 = désactivé (défaut : 0.9)
//   -s <entier>    graine du hasard ; 0 = différente à chaque lancement (défaut : 0)
//   -n <entier>    nombre maximal de tokens ; 0 = tout le contexte (défaut : 256)
//   -x <version>   MatMul : scalar (référence, identique à run.c) ou simd (défaut : scalar)
//   -b <entier>    banc de mesure : compare scalar et simd sur ce nombre de répétitions,
//                  puis quitte sans générer de texte
//
// Les six premières options sont celles de run.c, avec les mêmes valeurs par défaut.
// Pour mesurer, compiler en Release :
//   dotnet run -c Release --project LlmLab.Cli -- -b 5
// Sans -z, le tokenizer tok512.bin doit être dans le même dossier que le modèle.
//
// Exemple : dotnet run --project LlmLab.Cli -- -i "The little dog" -t 0.8 -s 42
// =====================================================================================

using System.Diagnostics;
using System.Globalization;
using System.Text;
using LlmLab.Cli;
using LlmLab.Inference;
using LlmLab.Tokenizer;

Console.OutputEncoding = Encoding.UTF8;

// ---- Lecture des options -------------------------------------------------------------
string? modelPath = null;
string? tokenizerOption = null;
string prompt = "Once upon a time";
float temperature = 1.0f;
float topP = 0.9f;
ulong seed = 0;
int steps = 256;
MatMulKind matMulKind = MatMulKind.Scalar;
int benchmarkRepetitions = 0;

try
{
    // Les options vont par paires : un nom (-t) suivi de sa valeur (0.8).
    if (args.Length % 2 != 0)
    {
        throw new FormatException("Chaque option doit être suivie d'une valeur.");
    }

    for (int i = 0; i < args.Length; i += 2)
    {
        string value = args[i + 1];
        switch (args[i])
        {
            case "-m": modelPath = value; break;
            case "-z": tokenizerOption = value; break;
            case "-i": prompt = value; break;
            case "-t": temperature = ParseFloat(value); break;
            case "-p": topP = ParseFloat(value); break;
            case "-s": seed = ulong.Parse(value, CultureInfo.InvariantCulture); break;
            case "-n": steps = int.Parse(value, CultureInfo.InvariantCulture); break;
            case "-b": benchmarkRepetitions = int.Parse(value, CultureInfo.InvariantCulture); break;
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

    if (temperature < 0f || topP < 0f || topP > 1f || steps < 0 || benchmarkRepetitions < 0)
    {
        throw new FormatException("Température >= 0, top-p entre 0 et 1, nombre de tokens et répétitions >= 0.");
    }
}
catch (Exception e) when (e is FormatException or OverflowException)
{
    Console.WriteLine($"Options invalides : {e.Message}");
    Console.WriteLine("Usage : LlmLab.Cli [-m modèle] [-z tokenizer] [-i texte] [-t température] [-p top-p] [-s graine] [-n tokens] [-x scalar|simd] [-b répétitions]");
    return 1;
}

modelPath ??= FindDefaultModel();

if (!File.Exists(modelPath))
{
    Console.WriteLine($"Modèle introuvable : {modelPath}");
    Console.WriteLine("Télécharge stories260K.bin et tok512.bin dans le dossier pc\\models (voir README.md).");
    return 1;
}

// -------------------------------------------------------------------------------------
// Étape 1 : la configuration du modèle.
// -------------------------------------------------------------------------------------
// Un modèle int8 (module 3) se reconnaît à son nombre magique ; son en-tête est différent.
bool isQuantized = QuantizedTransformer.IsQuantizedFile(modelPath);
ITransformer transformer = ModelLoader.Load(modelPath, matMulKind);
var config = transformer.Config;
long fileSize = new FileInfo(modelPath).Length;

Console.WriteLine($"Modèle           : {Path.GetFileName(modelPath)} ({fileSize:N0} octets)");
Console.WriteLine($"dim              : {config.Dim}");
Console.WriteLine($"hidden_dim       : {config.HiddenDim}");
Console.WriteLine($"n_layers         : {config.LayerCount}");
Console.WriteLine($"n_heads          : {config.HeadCount}  (head_size = {config.HeadSize})");
Console.WriteLine($"n_kv_heads       : {config.KvHeadCount}  (kv_dim = {config.KvDim})");
Console.WriteLine($"vocab_size       : {config.VocabSize}");
Console.WriteLine($"seq_len          : {config.SeqLen}");
Console.WriteLine($"classifier       : {(config.SharedClassifier ? "partagé avec les embeddings" : "séparé")}");

if (transformer is QuantizedTransformer quantizedModel)
{
    Console.WriteLine($"format           : int8, groupes de {quantizedModel.GroupSize}");
}
else
{
    // Nombre de float après l'en-tête, déduit de la taille du fichier.
    long floatCount = (fileSize - ModelConfig.HeaderSizeInBytes) / sizeof(float);
    Console.WriteLine($"poids (fichier)  : {floatCount:N0} float");
    Console.WriteLine($"poids (calculés) : {config.ExpectedWeightCount():N0} float");
}

// -------------------------------------------------------------------------------------
// Étape 7 (option -b) : le banc de mesure remplace la génération.
// -------------------------------------------------------------------------------------
if (benchmarkRepetitions > 0)
{
    if (isQuantized)
    {
        Console.WriteLine("Le banc de mesure -b compare deux versions de MatMul en float : il ne s'applique pas à un modèle int8.");
        return 1;
    }

    Benchmark.Run(modelPath, benchmarkRepetitions);
    return 0;
}

// -------------------------------------------------------------------------------------
// Étape 5 : le forward pass. On donne le texte de départ au modèle et on affiche
// les tokens qu'il juge les plus probables pour la suite.
// -------------------------------------------------------------------------------------
// ?? : la valeur de gauche si elle n'est pas null, sinon celle de droite.
string tokenizerPath = tokenizerOption
    ?? Path.Combine(Path.GetDirectoryName(Path.GetFullPath(modelPath))!, "tok512.bin");
if (!File.Exists(tokenizerPath))
{
    Console.WriteLine($"Tokenizer introuvable : {tokenizerPath} (forward pass non exécuté).");
    return 1;
}

var tokenizer = BpeTokenizer.Load(tokenizerPath, config.VocabSize);

// Texte → tokens, avec le token de début (BOS) que le modèle attend toujours en premier.
IReadOnlyList<int> tokens = tokenizer.Encode(prompt, addBos: true, addEos: false);

if (tokens.Count > config.SeqLen)
{
    Console.WriteLine($"Texte de départ trop long : {tokens.Count} tokens pour un contexte de {config.SeqLen}.");
    return 1;
}

// On fait passer les tokens un par un, dans l'ordre. Seuls les logits du DERNIER
// nous intéressent : ce sont eux qui prédisent le token suivant. Les appels
// précédents servent à remplir le cache KV (la mémoire du contexte).
float[] logits = [];
for (int position = 0; position < tokens.Count; position++)
{
    logits = transformer.Forward(tokens[position], position);
}

// Logits (scores bruts) → probabilités. On travaille sur une copie : le tableau
// renvoyé par Forward est un tampon interne du modèle.
float[] probabilities = (float[])logits.Clone();
MathOps.Softmax(probabilities);

Console.WriteLine();
Console.WriteLine($"Texte de départ  : « {prompt} »");
Console.WriteLine($"Tokens           : {string.Join(' ', tokens)}");
Console.WriteLine("Suite la plus probable selon le modèle :");

// Les 5 tokens les plus probables : on trie les identifiants par probabilité décroissante.
foreach (int id in Enumerable.Range(0, probabilities.Length)
                             .OrderByDescending(i => probabilities[i])
                             .Take(5))
{
    Console.WriteLine($"  {probabilities[id],6:P1}  token {id,3}  « {tokenizer.GetTokenText(id)} »");
}

// -------------------------------------------------------------------------------------
// Étape 6 : la génération. Le sampler choisit un token, on l'affiche, on le redonne
// au modèle, et on recommence.
// -------------------------------------------------------------------------------------
var sampler = new Sampler(config.VocabSize, temperature, topP, seed);
var generator = new TokenGenerator(transformer, sampler);

Console.WriteLine();
Console.WriteLine($"Génération       : température {temperature.ToString(CultureInfo.InvariantCulture)}, " +
                  $"top-p {topP.ToString(CultureInfo.InvariantCulture)}, graine {sampler.Seed}, {steps} tokens au plus, MatMul {matMulKind}");
Console.WriteLine();

// Le décodeur transforme les tokens en texte au fil de l'eau. On lui donne d'abord
// BOS : c'est ce qui lui fait retirer l'espace au début du premier mot.
var decoder = new TokenStreamDecoder(tokenizer);
decoder.Append(tokens[0]);

// Generate() calcule les tokens À LA DEMANDE : chaque tour de ce foreach déclenche
// un appel au modèle. Le texte apparaît donc mot après mot.
// Étape 7 : on chronomètre. Comme run.c, on ne démarre le chronomètre qu'APRÈS le
// premier token : le premier appel est ralenti par la compilation JIT de .NET.
int generatedCount = 0;
long startTimestamp = 0;

foreach (int token in generator.Generate(tokens, steps))
{
    Console.Write(decoder.Append(token));

    generatedCount++;
    if (generatedCount == 1)
    {
        startTimestamp = Stopwatch.GetTimestamp();
    }
}

Console.WriteLine();

if (generatedCount > 1)
{
    // Stopwatch est l'horloge de précision de .NET (bien plus fine que DateTime.Now).
    double seconds = Stopwatch.GetElapsedTime(startTimestamp).TotalSeconds;
    Console.WriteLine();
    Console.WriteLine($"Vitesse          : {(generatedCount - 1) / seconds:N0} tokens/s " +
                      $"({generatedCount} tokens, affichage compris)");
}

return 0;

// Lit un nombre décimal écrit avec un point ou une virgule (« 0.8 » ou « 0,8 »).
static float ParseFloat(string text) =>
    float.Parse(text.Replace(',', '.'), CultureInfo.InvariantCulture);

// Cherche le dossier "models" en remontant depuis le dossier de l'exécutable
// (bin/Debug/net10.0/...) jusqu'à trouver LlmLab.slnx.
static string FindDefaultModel()
{
    var dir = new DirectoryInfo(AppContext.BaseDirectory);
    while (dir is not null && !File.Exists(Path.Combine(dir.FullName, "LlmLab.slnx")))
    {
        dir = dir.Parent;
    }

    return dir is null
        ? "stories260K.bin"
        : Path.Combine(dir.FullName, "models", "stories260K.bin");
}
