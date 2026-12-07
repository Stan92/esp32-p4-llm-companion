namespace LlmLab.Tests;

/// <summary>Localise les fichiers du dossier pc\models depuis les tests.</summary>
internal static class TestPaths
{
    public static string ModelsDirectory
    {
        get
        {
            var dir = new DirectoryInfo(AppContext.BaseDirectory);
            while (dir is not null && !File.Exists(Path.Combine(dir.FullName, "LlmLab.slnx")))
            {
                dir = dir.Parent;
            }

            if (dir is null)
            {
                throw new DirectoryNotFoundException("LlmLab.slnx introuvable en remontant depuis les tests.");
            }

            return Path.Combine(dir.FullName, "models");
        }
    }

    public static string Stories260K => RequireFile("stories260K.bin");

    public static string Tok512 => RequireFile("tok512.bin");

    /// <summary>
    /// Logits de référence calculés par run.c pour « Once upon a time »
    /// (générés par pc\tools\reference-logits\build.bat).
    /// </summary>
    public static string Stories260KReferenceLogits => RequireReferenceFile("stories260K_logits.csv");

    /// <summary>
    /// Tokens générés par run.c pour « Once upon a time » avec plusieurs réglages
    /// (générés par pc\tools\reference-logits\build.bat).
    /// </summary>
    public static string Stories260KReferenceGeneration => RequireReferenceFile("stories260K_generation.csv");

    private static string RequireReferenceFile(string name)
    {
        // ModelsDirectory = pc\models ; les fichiers sont dans pc\LlmLab.Tests\Reference.
        string path = Path.Combine(ModelsDirectory, "..", "LlmLab.Tests", "Reference", name);
        if (!File.Exists(path))
        {
            throw new FileNotFoundException(
                $"Fichier manquant : {path}. Régénère-le avec pc\\tools\\reference-logits\\build.bat.", path);
        }

        return path;
    }

    private static string RequireFile(string name)
    {
        string path = Path.Combine(ModelsDirectory, name);
        if (!File.Exists(path))
        {
            throw new FileNotFoundException(
                $"Fichier manquant : {path}. Télécharge-le (voir pc\\README.md).", path);
        }

        return path;
    }
}
