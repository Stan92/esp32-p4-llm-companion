namespace LlmLab.DatasetGenerator;

/// <summary>
/// Compare la carte au PC : relit les lignes <c>MARQUEURS|…</c> d'un journal de la carte et
/// refait chaque remplacement avec <see cref="MarkerFormatter"/>. Les deux doivent être d'accord.
/// </summary>
/// <remarks>
/// Même méthode qu'au module 3 pour le moteur : le C# est la référence, le C++ en est la
/// traduction, et on vérifie la traduction sur des cas réels plutôt que de lui faire confiance.
/// <para>
/// Forme d'une ligne écrite par le firmware :
/// <c>MARQUEURS|entrée|phrase du modèle|phrase finale</c>, où la phrase finale vaut
/// <see cref="Refused"/> quand la carte a refusé la phrase.
/// </para>
/// </remarks>
public static class MarkerLogChecker
{
    /// <summary>Début des lignes à contrôler.</summary>
    public const string Prefix = "MARQUEURS|";

    /// <summary>Ce que la carte écrit à la place de la phrase finale quand elle la refuse.</summary>
    public const string Refused = "REFUS";

    /// <summary>Résultat d'un contrôle.</summary>
    /// <param name="Checked">Nombre de lignes <c>MARQUEURS|</c> contrôlées.</param>
    /// <param name="Differences">Une description par ligne où la carte et le PC ne sont pas d'accord.</param>
    public sealed record Report(int Checked, IReadOnlyList<string> Differences);

    /// <summary>Contrôle toutes les lignes <c>MARQUEURS|</c> ; les autres lignes sont ignorées.</summary>
    public static Report Check(IEnumerable<string> lines)
    {
        int count = 0;
        var differences = new List<string>();

        foreach (string rawLine in lines)
        {
            // TrimEnd : la carte termine ses lignes par « \r\n », le « \r » peut rester.
            string line = rawLine.TrimEnd();
            if (!line.StartsWith(Prefix, StringComparison.Ordinal))
            {
                continue;
            }

            count++;
            string[] parts = line.Split('|');
            if (parts.Length != 4)
            {
                differences.Add($"ligne mal formée : {line}");
                continue;
            }

            string input = parts[1];
            string phrase = parts[2];
            string fromBoard = parts[3];

            string expected = MarkerFormatter.TryFormat(phrase, input, out string text, out _) ? text : Refused;
            if (expected != fromBoard)
            {
                differences.Add($"{input} | {phrase}\n      carte : {fromBoard}\n      PC    : {expected}");
            }
        }

        return new Report(count, differences);
    }
}
