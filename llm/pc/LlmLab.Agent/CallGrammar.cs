using System.Text;
using LlmLab.DatasetGenerator;
using LlmLab.DatasetGenerator.Agent;
using LlmLab.Tokenizer;

namespace LlmLab.Agent;

/// <summary>
/// Une contrainte posée sur le choix du prochain token.
/// </summary>
/// <remarks>
/// Elle se glisse entre le modèle et l'échantillonneur : le modèle propose un score pour chaque
/// token (les logits), la contrainte élimine ceux qui sont interdits à cet endroit, et le choix
/// se fait parmi ceux qui restent.
/// </remarks>
public interface ITokenConstraint
{
    /// <summary>Début d'un nouvel échange.</summary>
    /// <param name="request">La demande, ex. <c>&lt;intent=pomodoro_start;min=25&gt;</c>.</param>
    void Reset(string request);

    /// <summary>Met à « moins l'infini » le score des tokens interdits à cet endroit.</summary>
    void Apply(Span<float> logits);

    /// <summary>Informe la contrainte du token que le modèle vient d'écrire.</summary>
    void Accept(int token);
}

/// <summary>
/// Le décodage contraint par grammaire (étape 4 du module 4) : garantit que tout appel d'outil
/// écrit par le modèle est valide.
/// </summary>
/// <remarks>
/// <para>
/// Le problème : un petit modèle peut écrire <c>get_wether(</c>, ou <c>start_pomodoro(abc)</c>.
/// Un appel mal écrit ne peut pas être exécuté.
/// </para>
/// <para>
/// La solution : dès que le modèle a écrit la balise <c>&lt;call&gt;</c>, on ne lui laisse le
/// choix qu'entre les tokens qui PROLONGENT un appel valide. Un token interdit reçoit le score
/// « moins l'infini » : sa probabilité devient exactement zéro, quelle que soit la température.
/// Le modèle garde la décision qui compte (QUEL outil appeler) ; il perd seulement la possibilité
/// de mal l'écrire.
/// </para>
/// <para>
/// C'est la technique des « sorties structurées » des grands moteurs, où la grammaire est un
/// schéma JSON. Ici elle est minuscule : une liste de noms d'outils, des parenthèses, et
/// éventuellement des chiffres.
/// </para>
/// </remarks>
public sealed class CallGrammar : ITokenConstraint
{
    /// <summary>Nombre maximal de chiffres d'un argument (180 minutes = 3 chiffres).</summary>
    public const int MaxArgumentDigits = 3;

    private readonly IReadOnlyList<ToolSpec> _tools;
    private readonly bool _exactArguments;
    private readonly int _callTagId;
    private readonly int _resultTagId;

    // Le texte de chaque token, lu une fois : on le consulte à chaque choix.
    private readonly string[] _tokenTexts;

    // true entre la balise <call> et la balise <result> : le modèle écrit un appel.
    private bool _inCall;

    // Ce que le modèle a écrit depuis <call>, ex. « start_ti ».
    private readonly StringBuilder _written = new();

    // Les champs de la demande en cours (pour le mode « arguments exacts »).
    private IReadOnlyList<Field> _requestFields = [];

    /// <summary>Prépare la grammaire.</summary>
    /// <param name="tokenizer">Tokenizer du modèle ; il doit contenir les deux balises.</param>
    /// <param name="tools">Outils autorisés.</param>
    /// <param name="exactArguments">
    /// <c>false</c> : l'argument d'un outil est une suite de chiffres quelconque (le modèle doit recopier la bonne valeur).
    /// <c>true</c> : l'argument doit être EXACTEMENT la valeur du champ de la demande (ex. <c>min=25</c> impose <c>25</c>).
    /// Le premier réglage mesure ce que le modèle sait faire ; le second garantit le résultat.
    /// </param>
    /// <exception cref="ArgumentException">Une balise manque dans le vocabulaire.</exception>
    public CallGrammar(BpeTokenizer tokenizer, IReadOnlyList<ToolSpec> tools, bool exactArguments = false)
    {
        _tools = tools;
        _exactArguments = exactArguments;
        _callTagId = tokenizer.FindToken(AgentFormat.CallTag);
        _resultTagId = tokenizer.FindToken(AgentFormat.ResultTag);
        if (_callTagId == -1 || _resultTagId == -1)
        {
            throw new ArgumentException("Le vocabulaire ne contient pas les balises <call> et <result>.", nameof(tokenizer));
        }

        _tokenTexts = new string[tokenizer.VocabSize];
        for (int id = 0; id < _tokenTexts.Length; id++)
        {
            _tokenTexts[id] = tokenizer.GetTokenText(id);
        }
    }

    /// <inheritdoc />
    public void Reset(string request)
    {
        _inCall = false;
        _written.Clear();
        try
        {
            _requestFields = ExampleFormat.ParseInput(request).Fields;
        }
        catch (FormatException)
        {
            _requestFields = [];
        }
    }

    /// <inheritdoc />
    public void Accept(int token)
    {
        if (token == _callTagId)
        {
            _inCall = true;
            _written.Clear();
        }
        else if (token == _resultTagId)
        {
            _inCall = false;
        }
        else if (_inCall)
        {
            _written.Append(_tokenTexts[token]);
        }
    }

    /// <inheritdoc />
    public void Apply(Span<float> logits)
    {
        if (!_inCall)
        {
            // Hors d'un appel, le modèle écrit librement. Une seule interdiction : la balise
            // <result> sans appel devant elle, qui tromperait l'orchestrateur.
            logits[_resultTagId] = float.NegativeInfinity;
            return;
        }

        string written = _written.ToString();

        // L'appel est complet (il se termine par « ) ») : la seule suite possible est <result>.
        if (IsCompleteCall(written))
        {
            for (int id = 0; id < logits.Length; id++)
            {
                if (id != _resultTagId)
                {
                    logits[id] = float.NegativeInfinity;
                }
            }

            return;
        }

        // Sinon : ne garder que les tokens dont le texte, ajouté à ce qui est écrit, reste le
        // DÉBUT d'un appel valide. Avec 512 tokens, ce contrôle ne coûte presque rien.
        int allowed = 0;
        for (int id = 0; id < logits.Length; id++)
        {
            string text = _tokenTexts[id];
            if (text.Length > 0 && IsCallPrefix(written + text))
            {
                allowed++;
            }
            else
            {
                logits[id] = float.NegativeInfinity;
            }
        }

        if (allowed == 0)
        {
            // Ne devrait pas arriver : il faudrait un vocabulaire où il manque une lettre
            // d'un nom d'outil. Mieux vaut le dire que de laisser l'échantillonneur diviser par zéro.
            throw new InvalidOperationException($"Aucun token ne peut prolonger l'appel « {written} ».");
        }
    }

    /// <summary><c>true</c> si <paramref name="text"/> est un appel valide et complet, ex. <c>start_pomodoro(25)</c>.</summary>
    public bool IsCompleteCall(string text) => text.EndsWith(')') && IsCallPrefix(text);

    /// <summary>
    /// <c>true</c> si <paramref name="text"/> est le début (ou la totalité) d'un appel valide :
    /// <c>get_w</c>, <c>start_pomodoro(2</c>, <c>get_weather()</c>.
    /// </summary>
    public bool IsCallPrefix(string text)
    {
        foreach (ToolSpec tool in _tools)
        {
            string head = tool.Name + "(";

            // Outil sans argument : un seul texte possible, « nom() ».
            if (tool.ArgumentField is null)
            {
                if ((head + ")").StartsWith(text, StringComparison.Ordinal))
                {
                    return true;
                }

                continue;
            }

            // Outil avec argument. Tant qu'on n'a pas dépassé « nom( », il suffit d'en être le début.
            if (head.StartsWith(text, StringComparison.Ordinal))
            {
                return true;
            }

            if (!text.StartsWith(head, StringComparison.Ordinal))
            {
                continue;
            }

            // Après « nom( » : des chiffres, puis éventuellement « ) ».
            string rest = text[head.Length..];
            bool closed = rest.EndsWith(')');
            string digits = closed ? rest[..^1] : rest;
            if (IsValidArgument(tool, digits, closed))
            {
                return true;
            }
        }

        return false;
    }

    /// <summary>Vérifie les chiffres écrits entre les parenthèses.</summary>
    /// <param name="tool">L'outil appelé.</param>
    /// <param name="digits">Les chiffres écrits jusqu'ici.</param>
    /// <param name="closed"><c>true</c> si la parenthèse est fermée : l'argument est alors complet.</param>
    private bool IsValidArgument(ToolSpec tool, string digits, bool closed)
    {
        if (digits.Length > MaxArgumentDigits || !digits.All(char.IsAsciiDigit))
        {
            return false;
        }

        // Une parenthèse fermée sur rien : « start_pomodoro() » n'est pas valide.
        if (closed && digits.Length == 0)
        {
            return false;
        }

        if (!_exactArguments)
        {
            return true;
        }

        // Mode exact : les chiffres doivent être le début (ou, parenthèse fermée, la totalité)
        // de la valeur donnée dans la demande.
        string? expected = _requestFields.FirstOrDefault(field => field.Name == tool.ArgumentField).Value;
        if (expected is null)
        {
            return false;   // la demande ne donne pas cette valeur : cet outil ne peut pas être appelé
        }

        return closed ? digits == expected : expected.StartsWith(digits, StringComparison.Ordinal);
    }
}
