// ============================================================================
// TemplateGenerator.cpp — Implémentation
// ============================================================================

#include "TemplateGenerator.h"

namespace companion::agents {

    TemplateGenerator::TemplateGenerator()
    {
        reponses_["salutation"] = "Bonjour Stan !";
        reponses_["pause"]      = "Tu travailles depuis longtemps, fais une petite pause !";
        reponses_["pomodoro"]   = "C'est parti pour 25 minutes de concentration.";
    }

    std::string TemplateGenerator::Generate(const std::string& intent)
    {
        auto it = reponses_.find(intent);
        if (it != reponses_.end())
        {
            return it->second;
        }
        return "Je n'ai pas compris l'intention '" + intent + "'.";
    }

    std::string TemplateGenerator::Name() const
    {
        return "TemplateGenerator";
    }

} // namespace companion::agents
