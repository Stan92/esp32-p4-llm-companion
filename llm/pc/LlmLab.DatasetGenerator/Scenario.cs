namespace LlmLab.DatasetGenerator;

/// <summary>
/// Une situation tirée au sort pour une intention : les champs envoyés au modèle,
/// et le nom de la « situation » qui décide quelle famille de phrases convient.
/// </summary>
/// <remarks>
/// Exemple pour l'intention <c>sortie</c> : champs <c>meteo=pluie</c>, <c>temp_ext=9</c>,
/// situation <c>pluie</c>. Les phrases de la section <c>[pluie]</c> du fichier
/// <c>Templates\sortie.txt</c> parlent toutes de parapluie.
/// <para>
/// La situation n'est PAS écrite dans l'entrée du modèle : c'est justement ce qu'il doit
/// apprendre à déduire des champs (9 degrés et de la pluie = prends un parapluie).
/// </para>
/// </remarks>
/// <param name="Situation">Nom de la section de phrases à utiliser.</param>
/// <param name="Fields">Champs de l'entrée, dans l'ordre où ils seront écrits.</param>
public sealed record Scenario(string Situation, IReadOnlyList<Field> Fields);
