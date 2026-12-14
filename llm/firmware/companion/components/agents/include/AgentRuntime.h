// ============================================================================
// AgentRuntime.h — L'orchestrateur : la boucle qui fait d'un modèle un AGENT
// ============================================================================
// Traduction de AgentRuntime du C# (llm\pc\LlmLab.Agent\AgentRuntime.cs).
//
//   répéter :
//       laisser le modèle écrire
//       s'il a écrit un appel d'outil → exécuter l'outil, écrire le résultat à la suite
//       sinon → c'est la réponse : on s'arrête
//
// Le modèle DÉCIDE (appeler un outil ou non, lequel) ; le code EXÉCUTE et
// VÉRIFIE (outil connu, nombre d'appels limité, résultat bien formé, phrase
// sans chiffre inventé).
// ============================================================================
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "CallGrammar.h"
#include "ITool.h"
#include "LlmEngine.h"

namespace companion::agents {

    // Un outil appelé pendant l'échange : ce que le modèle a demandé, ce que le code a rendu.
    struct AgentCall
    {
        std::string name;       // « get_weather »
        std::string argument;   // « 25 », ou vide
        std::string result;     // « meteo=pluie;temp_ext=9 »
    };

    // Le résultat d'un échange complet.
    struct AgentAnswer
    {
        bool success = false;      // true si une phrase affichable a été produite
        std::string text;          // la phrase finale, marqueurs remplacés ; vide en cas d'échec
        std::string phrase;        // la phrase telle que le modèle l'a écrite, avec ses marqueurs
        std::string transcript;    // tout l'échange sur une ligne : demande, appels, résultats, phrase
        std::string problem;       // la raison de l'échec ; vide en cas de succès
        int toolCalls = 0;         // nombre d'outils exécutés
        std::vector<AgentCall> calls;   // ces outils, dans l'ordre
    };

    // Quelqu'un qui veut voir la phrase finale pendant que le modèle l'écrit : il reçoit le
    // brouillon après chaque token, marqueurs déjà remplacés (« Il fait 22 degrés i »). Le
    // brouillon ne contient jamais de marqueur à moitié écrit ni de caractère incomplet.
    // La phrase définitive, elle, reste celle que rend Run : elle seule a passé le dernier
    // contrôle, et peut différer du dernier brouillon si elle est refusée.
    class IPhraseListener
    {
    public:
        virtual ~IPhraseListener() = default;
        virtual void OnPhraseDraft(const std::string& text) = 0;
    };

    // « private llm::ITextListener » : l'orchestrateur écoute le moteur, mais c'est un détail
    // interne ; vu de l'extérieur, il n'est pas un ITextListener.
    class AgentRuntime : private llm::ITextListener
    {
    public:
        // Nombre maximal d'appels d'outils par demande : le garde-fou contre un modèle qui boucle.
        static constexpr int kMaxCalls = 3;

        // Nombre maximal de tokens que le modèle peut écrire d'une traite.
        static constexpr int kMaxTokensPerStep = 96;

        // engine : le moteur, déjà chargé avec le modèle et le tokenizer du mode agent.
        // tools  : les outils disponibles. std::span<ITool* const> : une vue sur un tableau de
        //          pointeurs vers des outils (≈ IReadOnlyList<ITool>). Les outils et le tableau
        //          doivent vivre aussi longtemps que l'orchestrateur.
        // exactArguments : voir CallGrammar. true sur la carte.
        AgentRuntime(llm::LlmEngine& engine, std::span<ITool* const> tools, bool exactArguments = true);

        // Traite une demande de bout en bout.
        //   request     : "<intent=sortie>" ou "<intent=timer;min=25>"
        //   temperature : 0 = toujours le token le plus probable
        AgentAnswer Run(const std::string& request, float temperature, float topP = 0.9f, uint64_t seed = 1);

        // Branche un lecteur des brouillons de la phrase pour les prochains Run, ou le
        // débranche avec nullptr. L'objet doit vivre tant qu'il est branché.
        void SetPhraseListener(IPhraseListener* listener) { phraseListener_ = listener; }

    private:
        // Appelée par le moteur après chaque token (voir llm::ITextListener).
        void OnStepText(std::string_view text) override;

        IPhraseListener* phraseListener_ = nullptr;
        const std::string* draftInput_ = nullptr;   // les valeurs connues pendant un Run
        std::string lastDraft_;                     // le dernier brouillon donné au lecteur

        ITool* FindTool(std::string_view name) const;

        llm::LlmEngine& engine_;
        std::span<ITool* const> tools_;
        CallGrammar grammar_;
    };

} // namespace companion::agents
