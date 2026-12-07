namespace LlmLab.DatasetGenerator;

/// <summary>
/// Un exemple d'entraînement : ce que le modèle reçoit (<see cref="Input"/>) et ce qu'il doit
/// répondre (<see cref="Output"/>).
/// </summary>
/// <param name="Intent">Nom de l'intention (ex. <c>sortie</c>), gardé à part pour les statistiques.</param>
/// <param name="Situation">Famille de phrases utilisée (ex. <c>pluie</c>). N'est PAS écrite dans le fichier :
/// elle sert à répartir les exemples et, plus tard, à vérifier les réponses du modèle.</param>
/// <param name="Input">Entrée structurée, ex. <c>&lt;intent=sortie;meteo=pluie;temp_ext=9&gt;</c>.</param>
/// <param name="Output">Phrase attendue, ex. <c>Il pleut : prends un parapluie !</c>.</param>
public sealed record Example(string Intent, string Situation, string Input, string Output)
{
    /// <summary>
    /// La ligne écrite dans le fichier : l'entrée, une espace, la phrase.
    /// À l'entraînement, le modèle voit cette ligne entière et apprend à la continuer ;
    /// à l'usage, on lui donne seulement l'entrée et il écrit la suite.
    /// </summary>
    public string ToLine() => Input + " " + Output;
}
