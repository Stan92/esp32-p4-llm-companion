// ============================================================================
// ITool.h — Un outil que le modèle peut appeler
// ============================================================================
// Traduction de ITool / FakeTool du C# (llm\pc\LlmLab.Agent\ITool.cs).
//
// Patron « Commande » : l'orchestrateur (AgentRuntime) ne sait pas ce que fait
// un outil, il sait seulement l'exécuter. La même interface cache un faux outil
// (FakeTool, pour les contrôles) ou un vrai : le capteur BME680, le Pomodoro,
// la météo, les prévisions.
// ============================================================================
#pragma once

#include <string>
#include <string_view>

namespace companion::agents {

    class ITool
    {
    public:
        virtual ~ITool() = default;   // destructeur virtuel : obligatoire dans une interface

        // Le nom que le modèle écrit pour l'appeler, ex. "get_weather".
        virtual std::string_view Name() const = 0;

        // Exécute l'outil. Le résultat est un texte au format des champs
        // ("meteo=pluie;temp_ext=9"), ou "ok" s'il n'y a rien à rendre.
        //   argument : ce que le modèle a écrit entre les parenthèses ; vide s'il n'y a rien.
        virtual std::string Execute(std::string_view argument) = 0;
    };

    // Un faux outil : il rend le texte qu'on lui a donné, et il compte ses appels.
    // "final" : personne ne dérive de cette classe (≈ sealed en C#).
    class FakeTool final : public ITool
    {
    public:
        FakeTool(std::string_view name, std::string_view result) : name_(name), result_(result) {}

        std::string_view Name() const override { return name_; }

        std::string Execute(std::string_view /*argument*/) override
        {
            calls_++;
            return result_;
        }

        // Change ce que l'outil rendra au prochain appel.
        void SetResult(std::string_view result) { result_ = result; }

        // Nombre d'appels reçus depuis la création.
        int Calls() const { return calls_; }

    private:
        std::string name_;
        std::string result_;
        int calls_ = 0;
    };

} // namespace companion::agents
