// ============================================================================
// WeatherTool.h — L'outil get_weather, branché sur la vraie météo
// ============================================================================
// Même principe que les outils de RealTools.h : une fine enveloppe autour d'un
// service. Elle rend au modèle « meteo=pluie;temp_ext=9 ».
//
// Le modèle connaît sept mots de météo : les six du service (soleil, nuages, pluie,
// neige, orage, brouillard) et « nuit », le ciel dégagé quand il fait nuit. Sans ce
// septième mot, il annoncerait « grand soleil » à 23 heures. C'est ici que la
// traduction se fait : « soleil » de nuit devient « nuit ».
//
// Deux précautions :
//   - la température est BORNÉE à la plage vue par le modèle à l'entraînement
//     (-20 à 45 degrés) : hors de cette plage, il répond faux sans prévenir ;
//   - si la météo est indisponible (pas de Wi-Fi, service muet), l'outil rend un
//     texte vide. L'orchestrateur le refuse (« résultat mal formé ») et la demande
//     échoue proprement : c'est main.cpp qui affiche alors une phrase adaptée.
// ============================================================================
#pragma once

#include <algorithm>   // std::clamp
#include <string>
#include <string_view>

#include "ITool.h"
#include "WeatherService.h"

namespace companion::tools {

    inline constexpr int kMinOutdoorTemperature = -20;
    inline constexpr int kMaxOutdoorTemperature = 45;

    class WeatherTool final : public agents::ITool
    {
    public:
        explicit WeatherTool(wifi::WeatherService& weather) : weather_(weather) {}
        std::string_view Name() const override { return "get_weather"; }
        std::string Execute(std::string_view /*argument*/) override
        {
            wifi::Weather now;
            if (!weather_.Get(now))
            {
                return "";
            }

            // std::clamp(valeur, min, max) ≈ Math.Clamp.
            const int temperature = std::clamp(now.temperature, kMinOutdoorTemperature, kMaxOutdoorTemperature);
            const std::string kind = (now.kind == "soleil" && !now.isDay) ? "nuit" : now.kind;
            return "meteo=" + kind + ";temp_ext=" + std::to_string(temperature);
        }

    private:
        wifi::WeatherService& weather_;
    };

} // namespace companion::tools
