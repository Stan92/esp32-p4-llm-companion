using System.Text;
using LlmLab.Agent;
using LlmLab.Inference;
using LlmLab.Tokenizer;

namespace LlmLab.Tests.Agent;

/// <summary>
/// Outils des tests du module 4 : un petit vocabulaire avec les balises, un faux modèle et une
/// fausse session. Le vrai modèle « agent » n'existe qu'après l'entraînement (étape 5) ; tout ce
/// qui se trouve autour peut être vérifié avant.
/// </summary>
internal static class AgentTestKit
{
    /// <summary>
    /// Fabrique un tokenizer de test : les 3 tokens spéciaux, les 256 tokens-octets, les
    /// caractères utiles un par un, les deux balises, et quelques tokens de plusieurs lettres
    /// (pour vérifier que la grammaire raisonne sur des morceaux, pas seulement lettre à lettre).
    /// </summary>
    public static BpeTokenizer NewTokenizer()
    {
        List<string> vocab = ["<unk>", "<s>", "</s>"];
        for (int value = 0; value < 256; value++)
        {
            vocab.Add($"<0x{value:X2}>");
        }

        foreach (char letter in " abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789()_<>=;.,:!'-")
        {
            vocab.Add(letter.ToString());
        }

        vocab.AddRange(["<call>", "<result>", "get", "_we", "ather", "start", "_pomodoro", "()", "25", " Il", "ok>"]);

        // Format du fichier (celui de llama2.c) : la longueur maximale d'un token, puis pour
        // chaque token son score, sa longueur et ses octets.
        string path = Path.Combine(Path.GetTempPath(), $"llmlab-agent-tok-{Guid.NewGuid():N}.bin");
        using (var writer = new BinaryWriter(File.Create(path)))
        {
            writer.Write(vocab.Max(token => Encoding.UTF8.GetByteCount(token)));
            foreach (string token in vocab)
            {
                byte[] bytes = Encoding.UTF8.GetBytes(token);
                writer.Write((float)bytes.Length);   // score : un token plus long fusionne d'abord
                writer.Write(bytes.Length);
                writer.Write(bytes);
            }
        }

        try
        {
            return BpeTokenizer.Load(path, vocab.Count);
        }
        finally
        {
            File.Delete(path);
        }
    }

    /// <summary>
    /// Un faux modèle : à chaque appel, il « préfère » le token désigné par une fonction donnée
    /// par le test, et il note tous les appels reçus (token, position).
    /// </summary>
    /// <param name="vocabSize">Taille du vocabulaire.</param>
    /// <param name="seqLen">Taille du contexte.</param>
    /// <param name="preferred">Reçoit (token lu, position) et rend le token à favoriser pour la suite.</param>
    public sealed class FakeTransformer(int vocabSize, int seqLen, Func<int, int, int> preferred) : ITransformer
    {
        private readonly float[] _logits = new float[vocabSize];

        /// <summary>Les appels reçus, dans l'ordre : sert à vérifier que rien n'est lu deux fois.</summary>
        public List<(int Token, int Position)> Calls { get; } = [];

        public ModelConfig Config { get; } = new(8, 16, 1, 1, 1, vocabSize, seqLen, true);

        public float[] Forward(int token, int position)
        {
            Calls.Add((token, position));

            // Un petit score différent pour chaque token (pas d'égalité), et un grand score
            // pour le token préféré.
            for (int id = 0; id < _logits.Length; id++)
            {
                _logits[id] = -id * 0.001f;
            }

            _logits[preferred(token, position)] = 10f;
            return _logits;
        }
    }

    /// <summary>
    /// Une fausse session : elle rend, dans l'ordre, les générations écrites par le test, et elle
    /// note ce que l'orchestrateur lui écrit.
    /// </summary>
    public sealed class ScriptedSession(params Generation[] script) : ITextSession
    {
        private int _next;

        /// <summary>La demande reçue par <see cref="Start"/>.</summary>
        public string Request { get; private set; } = string.Empty;

        /// <summary>Les textes écrits par l'orchestrateur (les résultats d'outils).</summary>
        public List<string> Appended { get; } = [];

        public void Start(string request) => Request = request;

        public void Append(string text) => Appended.Add(text);

        public Generation Generate(int maxTokens) => script[_next++];
    }

    /// <summary>Raccourci : le modèle a écrit un appel puis la balise <c>&lt;result&gt;</c>.</summary>
    public static Generation Call(string call) => new("<call>" + call, StopReason.ResultTag, 5);

    /// <summary>Raccourci : le modèle a écrit sa phrase finale (précédée d'une espace, comme à l'entraînement).</summary>
    public static Generation Phrase(string phrase) => new(" " + phrase, StopReason.EndOfText, 10);
}
