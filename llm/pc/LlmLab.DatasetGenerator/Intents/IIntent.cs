namespace LlmLab.DatasetGenerator.Intents;

/// <summary>
/// Une intention du compagnon : ce qu'on lui demande de dire (annoncer la météo, lancer un Pomodoro…).
/// </summary>
/// <remarks>
/// C'est le patron « Stratégie » : chaque intention sait tirer ses propres situations, et le
/// générateur les traite toutes de la même façon. Ajouter une intention = ajouter une classe
/// et un fichier de phrases, sans toucher au reste.
/// </remarks>
public interface IIntent
{
    /// <summary>Nom écrit dans l'entrée (<c>intent=nom</c>) ; c'est aussi le nom du fichier de phrases.</summary>
    string Name { get; }

    /// <summary>
    /// Toutes les situations que <see cref="Draw"/> peut renvoyer. Sert à vérifier que le fichier
    /// de phrases contient bien une section pour chacune, et aucune section en trop.
    /// </summary>
    IReadOnlyList<string> Situations { get; }

    /// <summary>Tire une situation au hasard : des valeurs plausibles et la famille de phrases qui convient.</summary>
    Scenario Draw(Random random);

    /// <summary>
    /// LA règle de l'intention : à partir des champs, quelle situation ? <see cref="Draw"/> s'en sert
    /// pour fabriquer les exemples, et le banc d'évaluation pour savoir ce que le modèle aurait dû
    /// répondre. Une seule règle pour les deux : ils ne peuvent pas diverger.
    /// </summary>
    /// <exception cref="KeyNotFoundException">Un champ attendu est absent.</exception>
    /// <exception cref="FormatException">Un champ numérique ne contient pas un entier.</exception>
    string Classify(IReadOnlyList<Field> fields);
}
