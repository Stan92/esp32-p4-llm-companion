using LlmLab.DatasetGenerator;
using LlmLab.DatasetGenerator.Intents;

namespace LlmLab.Evaluation;

/// <summary>
/// L'index de toutes les phrases que les gabarits peuvent produire : pour une phrase donnée,
/// à quelle(s) situation(s) appartient-elle ?
/// </summary>
/// <remarks>
/// Le jeu de données ne compte que quelques centaines de phrases possibles. On peut donc toutes
/// les développer et les ranger dans un dictionnaire : reconnaître une réponse du modèle devient
/// une simple recherche par clé, exacte et instantanée.
/// <para>
/// Une même phrase peut appartenir à plusieurs situations (« Ce n'est pas l'idéal : il fait
/// &lt;TEMP&gt;. » convient au chaud comme au froid) : d'où un ensemble de situations.
/// </para>
/// </remarks>
public sealed class PhraseIndex
{
    private readonly Dictionary<(string Intent, string Phrase), HashSet<string>> _situations = [];

    /// <summary>Construit l'index à partir des intentions et de leurs gabarits.</summary>
    public PhraseIndex(IReadOnlyList<IIntent> intents, PhraseBook phrases)
    {
        foreach (IIntent intent in intents)
        {
            foreach (string situation in intent.Situations)
            {
                foreach (string template in phrases.TemplatesOf(intent.Name, situation))
                {
                    foreach (string phrase in Spintax.ExpandAll(template))
                    {
                        var key = (intent.Name, phrase);
                        if (!_situations.TryGetValue(key, out HashSet<string>? set))
                        {
                            set = [];
                            _situations.Add(key, set);
                        }

                        set.Add(situation);
                    }
                }
            }
        }
    }

    /// <summary>Nombre de couples (intention, phrase) connus.</summary>
    public int Count => _situations.Count;

    /// <summary>
    /// Les situations auxquelles appartient cette phrase pour cette intention, ou <c>null</c>
    /// si aucun gabarit ne la produit (phrase inventée par le modèle).
    /// </summary>
    public IReadOnlySet<string>? SituationsOf(string intent, string phrase) =>
        _situations.TryGetValue((intent, phrase), out HashSet<string>? set) ? set : null;
}
