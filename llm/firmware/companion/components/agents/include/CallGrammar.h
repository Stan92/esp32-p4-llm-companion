// ============================================================================
// CallGrammar.h — Le décodage contraint : des appels d'outils toujours valides
// ============================================================================
// Traduction de CallGrammar du C# (llm\pc\LlmLab.Agent\CallGrammar.cs).
//
// Dès que le modèle a écrit la balise <call>, on ne lui laisse le choix
// qu'entre les tokens qui PROLONGENT un appel valide : les autres reçoivent le
// score « moins l'infini », donc une probabilité nulle. Le modèle garde la
// décision (quel outil) ; il perd la possibilité de mal l'écrire.
// ============================================================================
#pragma once

#include <span>
#include <string>
#include <string_view>

#include "BpeTokenizer.h"
#include "LlmEngine.h"   // ITokenConstraint

namespace companion::agents {

    // La description d'un outil pour la grammaire : son nom, et le champ de la demande
    // recopié entre les parenthèses (vide si l'outil n'a pas d'argument).
    struct ToolSpec
    {
        std::string_view name;
        std::string_view argumentField;
    };

    // La liste fermée des outils. MÊME contenu que ToolCatalog.cs.
    // "inline constexpr" : une constante définie dans un .h, partagée par tous les fichiers
    // qui l'incluent, construite à la compilation.
    inline constexpr ToolSpec kTools[] = {
        {"get_weather",      ""},
        {"read_environment", ""},
        {"start_pomodoro",   "min"},
        {"stop_pomodoro",    ""},
        {"get_forecast",     ""},   // prévision de demain
        {"get_rain",         ""},   // risque de pluie des prochaines heures
        {"get_pressure",     ""},   // baromètre : tendance de la pression
    };

    class CallGrammar final : public llm::ITokenConstraint
    {
    public:
        // Nombre maximal de chiffres d'un argument (180 minutes = 3 chiffres).
        static constexpr int kMaxArgumentDigits = 3;

        // tokenizer      : celui du modèle ; il doit vivre aussi longtemps que la grammaire.
        // exactArguments : false = l'argument est une suite de chiffres quelconque ;
        //                  true  = il doit être EXACTEMENT la valeur donnée dans la demande
        //                          (min=25 impose 25). C'est le réglage de la carte.
        CallGrammar(const llm::BpeTokenizer& tokenizer, bool exactArguments);

        // false si le vocabulaire n'a pas les balises <call> et <result>.
        bool IsUsable() const { return callTagId_ != -1 && resultTagId_ != -1; }

        // --- ITokenConstraint ---
        void Reset(const std::string& request) override;
        void Apply(std::span<float> logits) override;
        void Accept(int token) override;

        // true si "text" est le début (ou la totalité) d'un appel valide :
        // "get_w", "start_timer(2", "get_weather()".
        bool IsCallPrefix(std::string_view text) const;

        // true si "text" est un appel valide ET complet : "start_timer(25)".
        bool IsCompleteCall(std::string_view text) const;

    private:
        bool IsValidArgument(const ToolSpec& tool, std::string_view digits, bool closed) const;

        // "&" : une référence, pas une copie. Le tokenizer appartient au moteur.
        const llm::BpeTokenizer& tokenizer_;
        bool exactArguments_;
        int callTagId_;
        int resultTagId_;

        bool inCall_ = false;      // true entre <call> et <result>
        std::string written_;      // ce que le modèle a écrit depuis <call>
        std::string request_;      // la demande en cours (pour les arguments exacts)
        std::string candidate_;    // tampon réutilisé par Apply, pour ne pas allouer à chaque token
    };

} // namespace companion::agents
