namespace LlmLab.Agent;

/// <summary>
/// Un outil que le modèle peut appeler : un nom, et une action qui rend un texte.
/// </summary>
/// <remarks>
/// C'est le patron « Commande » : l'orchestrateur ne sait pas ce que fait un outil, il sait
/// seulement l'exécuter. Sur le PC, les outils sont des faux (<see cref="FakeTool"/>) ; sur la
/// carte (module 5), la même interface cachera le capteur BME680, le Pomodoro ou la météo.
/// </remarks>
public interface ITool
{
    /// <summary>Le nom que le modèle écrit pour l'appeler, ex. <c>get_weather</c>.</summary>
    string Name { get; }

    /// <summary>
    /// Exécute l'outil. Le résultat est un texte au format des champs
    /// (<c>meteo=pluie;temp_ext=9</c>), ou <c>ok</c> s'il n'y a rien à rendre.
    /// </summary>
    /// <param name="argument">Ce que le modèle a écrit entre les parenthèses ; vide s'il n'y a rien.</param>
    string Execute(string argument);
}

/// <summary>
/// Un faux outil pour les tests et le banc : il rend ce que lui dit une fonction, et il note
/// les appels qu'il a reçus.
/// </summary>
/// <param name="name">Nom de l'outil.</param>
/// <param name="answer">Fonction qui fabrique le résultat à partir de l'argument.</param>
public sealed class FakeTool(string name, Func<string, string> answer) : ITool
{
    private readonly List<string> _calls = [];

    /// <summary>Un faux outil qui rend toujours le même résultat.</summary>
    public FakeTool(string name, string result)
        : this(name, _ => result)
    {
    }

    /// <inheritdoc />
    public string Name => name;

    /// <summary>Les arguments reçus, dans l'ordre des appels : un test peut vérifier ce que le modèle a demandé.</summary>
    public IReadOnlyList<string> Calls => _calls;

    /// <inheritdoc />
    public string Execute(string argument)
    {
        _calls.Add(argument);
        return answer(argument);
    }
}
