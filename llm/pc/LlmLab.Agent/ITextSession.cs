namespace LlmLab.Agent;

/// <summary>Pourquoi une génération s'est arrêtée.</summary>
public enum StopReason
{
    /// <summary>Le modèle a terminé son texte (token de fin).</summary>
    EndOfText,

    /// <summary>
    /// Le modèle a écrit la balise <c>&lt;result&gt;</c> : il vient de finir un appel d'outil et
    /// attend que le code écrive le résultat.
    /// </summary>
    ResultTag,

    /// <summary>La limite de tokens demandée est atteinte : le texte est coupé.</summary>
    MaxTokens,

    /// <summary>Le contexte du modèle est plein (<c>SeqLen</c> tokens) : impossible de continuer.</summary>
    ContextFull,
}

/// <summary>Ce que le modèle a écrit pendant une génération.</summary>
/// <param name="Text">Le texte écrit (sans la balise <c>&lt;result&gt;</c> finale s'il y en a une).</param>
/// <param name="Reason">Pourquoi la génération s'est arrêtée.</param>
/// <param name="Tokens">Nombre de tokens écrits par le modèle.</param>
public sealed record Generation(string Text, StopReason Reason, int Tokens);

/// <summary>
/// Une « session » avec le modèle : un texte qui s'allonge, écrit à tour de rôle par le code
/// et par le modèle.
/// </summary>
/// <remarks>
/// Jusqu'au module 3, générer voulait dire « donner une entrée, obtenir la réponse entière ».
/// Un agent a besoin de plus : s'arrêter au milieu (le modèle demande un outil), ajouter du texte
/// (le résultat), puis laisser le modèle continuer SANS recalculer le début. C'est ce que permet
/// le cache KV, et c'est ce que cette interface expose.
/// <para>
/// Comparaison C# : un <c>StringBuilder</c> partagé entre deux auteurs, dont l'un est le modèle.
/// </para>
/// <para>
/// L'interface permet de tester l'orchestrateur avec une fausse session, qui « joue » un
/// scénario écrit d'avance, sans charger de modèle.
/// </para>
/// </remarks>
public interface ITextSession
{
    /// <summary>Recommence un échange : vide le contexte et y écrit la demande.</summary>
    /// <param name="request">La demande, ex. <c>&lt;intent=sortie&gt;</c>.</param>
    void Start(string request);

    /// <summary>Le code écrit du texte à la suite (le résultat d'un outil).</summary>
    void Append(string text);

    /// <summary>Le modèle écrit la suite, jusqu'à une des raisons d'arrêt de <see cref="StopReason"/>.</summary>
    /// <param name="maxTokens">Nombre maximal de tokens que le modèle peut écrire dans ce tour.</param>
    Generation Generate(int maxTokens);
}
