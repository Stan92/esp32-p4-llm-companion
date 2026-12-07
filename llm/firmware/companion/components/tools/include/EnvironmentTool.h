// ============================================================================
// EnvironmentTool.h — L'outil read_environment, branché sur le vrai capteur
// ============================================================================
// Même principe que WeatherTool.h : une fine enveloppe autour d'un service.
// Elle rend au modèle « temp=22;hum=45;cov=bas ».
//
// Deux précautions, les mêmes que pour la météo :
//   - les valeurs sont BORNÉES aux plages vues par le modèle à l'entraînement
//     (5 à 40 degrés, 10 à 95 % d'humidité) : hors de ces plages, il répond faux
//     sans prévenir ;
//   - si le capteur est muet, l'outil rend un texte vide. L'orchestrateur le
//     refuse et la demande échoue proprement : c'est main.cpp qui affiche alors
//     une phrase adaptée.
// ============================================================================
#pragma once

#include <algorithm>   // std::clamp
#include <string>
#include <string_view>

#include "EnvironmentService.h"
#include "ITool.h"

namespace companion::tools {

    inline constexpr int kMinIndoorTemperature = 5;
    inline constexpr int kMaxIndoorTemperature = 40;
    inline constexpr int kMinHumidity = 10;
    inline constexpr int kMaxHumidity = 95;

    class EnvironmentTool final : public agents::ITool
    {
    public:
        explicit EnvironmentTool(sensors::EnvironmentService& environment) : environment_(environment) {}
        std::string_view Name() const override { return "read_environment"; }
        std::string Execute(std::string_view /*argument*/) override
        {
            sensors::Environment now;
            if (!environment_.Get(now))
            {
                return "";
            }

            const int temperature = std::clamp(now.temperature, kMinIndoorTemperature, kMaxIndoorTemperature);
            const int humidity = std::clamp(now.humidity, kMinHumidity, kMaxHumidity);
            return "temp=" + std::to_string(temperature) + ";hum=" + std::to_string(humidity) +
                   ";cov=" + sensors::ToCorpusWord(now.air);
        }

    private:
        sensors::EnvironmentService& environment_;
    };

} // namespace companion::tools
