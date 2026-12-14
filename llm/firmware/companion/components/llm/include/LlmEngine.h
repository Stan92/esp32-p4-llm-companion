// ============================================================================
// LlmEngine.h — La façade du composant : charger un modèle, générer du texte
// ============================================================================
// C'est la seule classe que le reste du firmware a besoin de connaître.
// Elle assemble ModelStorage (flash), Transformer (calcul), BpeTokenizer
// (texte <-> tokens) et Sampler (choix du token).
// ============================================================================

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "BpeTokenizer.h"
#include "FloatBuffer.h"
#include "ModelConfig.h"
#include "ModelStorage.h"
#include "Sampler.h"
#include "Transformer.h"

namespace companion::llm {

    // Où lire les poids pendant le calcul.
    // "enum class" : énumération typée, comme un enum C# (WeightsLocation::Flash).
    enum class WeightsLocation
    {
        Flash,   // directement dans la flash projetée : aucune RAM consommée, mais 5 fois plus lent (mesuré)
        Psram,   // copie en PSRAM au chargement : consomme la taille du modèle
    };

    // Où allouer les petits tampons de travail (x, xb, logits…).
    enum class BufferLocation
    {
        Psram,
        InternalRam,
    };

    // Mesures de la dernière génération.
    struct GenerationStats
    {
        int promptTokens = 0;          // tokens de l'entrée (BOS compris)
        int reusedTokens = 0;          // tokens de l'entrée déjà présents dans le cache KV (non recalculés)
        int generatedTokens = 0;       // tokens écrits par le modèle
        int modelCalls = 0;            // nombre d'appels au modèle réellement effectués
        int64_t promptMicros = 0;      // temps de calcul pour LIRE l'entrée, en microsecondes
        int64_t generationMicros = 0;  // temps de calcul pour ÉCRIRE la réponse
        bool finished = false;         // true si le modèle s'est arrêté de lui-même (BOS)

        // Appels au modèle par seconde, lecture et écriture confondues.
        float TokensPerSecond() const;
    };

    // ------------------------------------------------------------------------
    // La SESSION (module 5) : un texte qui s'allonge, écrit à tour de rôle par le
    // code et par le modèle. Traduction de ITextSession / ModelSession du C#
    // (llm\pc\LlmLab.Agent). Le modèle écrit jusqu'à une balise, le code ajoute le
    // résultat d'un outil, le modèle reprend : rien de ce qui est déjà lu n'est recalculé.
    // ------------------------------------------------------------------------

    // Pourquoi une génération s'est arrêtée.
    enum class StopReason
    {
        EndOfText,     // le modèle a terminé son texte (token BOS)
        ResultTag,     // le modèle a écrit <result> : il attend le résultat d'un outil
        MaxTokens,     // limite de tokens atteinte : texte coupé
        ContextFull,   // le contexte du modèle est plein
        Error,         // moteur non chargé, session non commencée, ou vocabulaire sans balises
    };

    // Ce que le modèle a écrit pendant un tour de génération.
    struct SessionStep
    {
        std::string text;                       // sans la balise <result> finale
        StopReason reason = StopReason::Error;
        int tokens = 0;                         // tokens écrits par le modèle
    };

    // ------------------------------------------------------------------------
    // Le RELEVÉ d'une génération : ce que le modèle « pensait » à chaque token écrit.
    // Il sert à montrer le travail du modèle, pas à le faire : il ne change aucun résultat.
    // ------------------------------------------------------------------------

    // Un token que le modèle envisageait, et la probabilité qu'il lui donnait (0 à 1).
    struct TokenCandidate
    {
        int token = -1;
        float probability = 0.0f;
    };

    // Un token écrit par le modèle.
    struct TokenTrace
    {
        int token = -1;                // le token choisi (BpeTokenizer::kBosToken : « j'ai fini »)
        float probability = 0.0f;      // la probabilité que le modèle lui donnait
        TokenCandidate best[3];        // ses trois favoris, du plus probable au moins probable
        int allowed = 0;               // combien de tokens la contrainte laissait permis (tout le
                                       // vocabulaire s'il n'y en a pas ; 1 = le choix était imposé)
        int32_t micros = 0;            // temps de calcul de ce token : le choisir, puis le relire
        int step = 0;                  // numéro du tour de génération (0 = avant le premier outil)
    };

    // Une contrainte sur le choix du prochain token. C'est le « décodage contraint » :
    // avant chaque tirage, on interdit les tokens qui donneraient un texte invalide.
    // Interface : le moteur ne sait pas ce que fait la contrainte, il l'appelle au bon moment.
    // La grammaire des appels d'outils (CallGrammar, composant agents) l'implémente.
    class ITokenConstraint
    {
    public:
        virtual ~ITokenConstraint() = default;

        // Début d'un nouvel échange ; "request" est la demande (<intent=…>).
        virtual void Reset(const std::string& request) = 0;

        // Met à moins l'infini le score des tokens interdits à cet endroit.
        virtual void Apply(std::span<float> logits) = 0;

        // Le modèle vient d'écrire ce token.
        virtual void Accept(int token) = 0;
    };

    // Quelqu'un qui veut lire le texte pendant qu'il s'écrit. Le moteur l'appelle après
    // chaque token, avec tout le texte écrit depuis le début du tour de génération en cours.
    // (≈ un IProgress<string> en C#, ou un abonné à un événement.)
    // Attention : un token peut être la MOITIÉ d'un caractère accentué (un octet d'UTF-8 sur
    // deux) ; le texte reçu peut donc finir par un caractère incomplet.
    class ITextListener
    {
    public:
        virtual ~ITextListener() = default;
        virtual void OnStepText(std::string_view text) = 0;
    };

    class LlmEngine
    {
    public:
        // Charge le modèle et le tokenizer depuis leurs partitions.
        // Renvoie false (et écrit un log) en cas d'échec : partition absente, vide ou mémoire insuffisante.
        bool Load(const char* modelPartition = "model",
                  const char* tokenizerPartition = "tokenizer",
                  WeightsLocation weights = WeightsLocation::Psram,
                  BufferLocation buffers = BufferLocation::Psram);

        bool IsLoaded() const { return loaded_; }
        const ModelConfig& Config() const { return transformer_->Config(); }

        // true si le modèle chargé est au format int8.
        bool IsQuantized() const { return quantized_; }

        // Taille du modèle (en-tête + poids), en octets.
        size_t ModelBytes() const { return modelBytes_; }
        size_t WorkingBytes() const { return transformer_->BufferBytes() + transformer_->KvCacheBytes(); }

        // Génère la suite du texte "prompt" et renvoie UNIQUEMENT cette suite.
        //   maxTokens   : nombre maximal de tokens écrits par le modèle
        //   temperature : 0 = déterministe
        //   topP, seed  : utilisés seulement si temperature > 0
        // Renvoie une chaîne vide si le moteur n'est pas chargé ou si l'entrée est trop longue.
        std::string Generate(const std::string& prompt, int maxTokens, float temperature,
                             float topP = 0.9f, uint64_t seed = 1);

        const GenerationStats& LastStats() const { return stats_; }

        // ---- Session ----------------------------------------------------------------
        // Commence un échange : vide le contexte et y écrit la demande. Les statistiques
        // (LastStats) repartent de zéro et s'accumulent sur tout l'échange.
        //   constraint : contrainte sur le choix des tokens, ou nullptr. Le moteur n'en devient
        //                PAS propriétaire : l'objet doit vivre aussi longtemps que la session.
        // Renvoie false si le moteur n'est pas chargé ou si le vocabulaire n'a pas la balise <result>.
        bool StartSession(const std::string& request, float temperature, float topP = 0.9f,
                          uint64_t seed = 1, ITokenConstraint* constraint = nullptr);

        // Le code écrit du texte à la suite (le résultat d'un outil). Rien n'est calculé ici :
        // le modèle lira ces tokens au prochain SessionGenerate.
        void SessionAppend(const std::string& text);

        // Le modèle écrit la suite, au plus maxTokens tokens.
        SessionStep SessionGenerate(int maxTokens);

        // Demande au moteur de noter chaque token écrit pendant les sessions suivantes, à la
        // suite de "trace" (que l'appelant vide quand il veut). nullptr : ne plus rien noter.
        // Le moteur n'en devient pas propriétaire : le vecteur doit vivre tant qu'il est branché.
        // Les probabilités notées sont celles du modèle AVANT la température, le top-p et la
        // contrainte : ce qu'il croyait, pas ce que le tirage en a fait.
        void SetTrace(std::vector<TokenTrace>* trace) { trace_ = trace; }

        // Branche un lecteur du texte en cours d'écriture pendant les sessions (voir
        // ITextListener), ou le débranche avec nullptr. Le moteur n'en devient pas propriétaire.
        void SetTextListener(ITextListener* listener) { textListener_ = listener; }

        // Le vocabulaire, pour qui doit connaître le texte ou le numéro d'un token (la grammaire).
        const BpeTokenizer& Tokenizer() const { return tokenizer_; }

    private:
        ModelStorage modelStorage_;
        ModelStorage tokenizerStorage_;
        FloatBuffer weightsCopy_;     // copie du fichier modèle, avec WeightsLocation::Psram

        // Le moteur, float ou int8 selon le fichier. unique_ptr vers l'INTERFACE : le reste
        // de la classe ne sait pas lequel des deux est derrière (polymorphisme, comme en C#).
        std::unique_ptr<ITransformer> transformer_;
        bool quantized_ = false;
        BpeTokenizer tokenizer_;
        GenerationStats stats_;

        // Les tokens actuellement présents dans le cache KV, position par position.
        // Si l'entrée suivante commence par les mêmes tokens, leur calcul est déjà fait.
        std::vector<int> cachedTokens_;

        // ---- État de la session ------------------------------------------------------
        // Tous les tokens de l'échange. cachedTokens_ dit combien le modèle en a déjà LUS :
        // la différence entre les deux tailles est le « retard » à rattraper.
        std::vector<int> sessionTokens_;
        // Les scores du token qui suit le dernier token lu. C'est une VUE sur un tampon du
        // moteur : elle n'est valable que jusqu'au Forward suivant.
        std::span<float> sessionLogits_;
        // std::optional : le Sampler n'existe qu'entre StartSession et la fin de l'échange
        // (il n'a pas de constructeur sans paramètre, on ne peut pas le créer « vide »).
        std::optional<Sampler> sessionSampler_;
        ITokenConstraint* sessionConstraint_ = nullptr;
        int resultTagId_ = -1;

        // ---- Le relevé ---------------------------------------------------------------
        std::vector<TokenTrace>* trace_ = nullptr;
        ITextListener* textListener_ = nullptr;
        std::vector<float> traceScratch_;   // copie des scores, pour calculer les probabilités sans y toucher
        int sessionStep_ = 0;               // tours de génération déjà faits dans cette session
        size_t modelBytes_ = 0;
        bool loaded_ = false;
    };

} // namespace companion::llm
