// ============================================================================
// ForecastTools.h — Les deux outils des prévisions
// ============================================================================
//   get_forecast() : le temps de DEMAIN  → « demain=pluie;temp_min=4;temp_max=11 »
//   get_rain()     : le risque de pluie des prochaines heures → « risque=80 »
//
// Tous deux lisent les prévisions de WeatherService (Open-Meteo), celles-là mêmes que
// dessine le panneau « Prévisions ». Comme les autres outils, ils BORNENT ce qu'ils
// rendent aux plages que le modèle a vues à l'entraînement, et rendent un texte vide en
// cas d'échec : la demande échoue alors proprement.
//
// Le format et les noms des champs sont ceux de ToolCatalog.cs (GetForecast, GetRain),
// côté PC : toute modification se fait des deux côtés.
// ============================================================================
#pragma once

#include <algorithm>   // std::clamp, std::max, std::min
#include <string>
#include <string_view>

#include "ITool.h"            // Composant "agents"
#include "WeatherService.h"   // Composant "wifi"
#include "WeatherTool.h"      // kMinOutdoorTemperature, kMaxOutdoorTemperature

namespace companion::tools {

    // Sur combien d'heures get_rain regarde le risque de pluie.
    inline constexpr int kRainHours = 12;

    // get_forecast : le temps de demain.
    class ForecastTool final : public agents::ITool
    {
    public:
        explicit ForecastTool(wifi::WeatherService& weather) : weather_(weather) {}
        std::string_view Name() const override { return "get_forecast"; }
        std::string Execute(std::string_view /*argument*/) override
        {
            wifi::Forecast forecast;
            if (!weather_.GetForecast(forecast) || forecast.dayCount < 2)
            {
                return "";   // pas de réseau, ou pas de ligne « demain » dans la réponse
            }

            // days[0] = aujourd'hui, days[1] = demain.
            const wifi::ForecastDay& tomorrow = forecast.days[1];
            const int high = std::clamp(tomorrow.high, kMinOutdoorTemperature, kMaxOutdoorTemperature);
            // La minimale ne dépasse jamais la maximale (le modèle ne l'a jamais vu).
            const int low = std::min(std::clamp(tomorrow.low, kMinOutdoorTemperature, kMaxOutdoorTemperature), high);
            return std::string("demain=") + tomorrow.kind + ";temp_min=" + std::to_string(low) +
                   ";temp_max=" + std::to_string(high);
        }

    private:
        wifi::WeatherService& weather_;
    };

    // get_rain : la plus forte probabilité de pluie des douze prochaines heures.
    class RainTool final : public agents::ITool
    {
    public:
        explicit RainTool(wifi::WeatherService& weather) : weather_(weather) {}
        std::string_view Name() const override { return "get_rain"; }
        std::string Execute(std::string_view /*argument*/) override
        {
            wifi::Forecast forecast;
            if (!weather_.GetForecast(forecast) || forecast.hourCount < 1)
            {
                return "";
            }

            int risk = 0;
            const int hours = std::min(forecast.hourCount, kRainHours);
            for (int i = 0; i < hours; i++)
            {
                risk = std::max(risk, forecast.rainPercent[i]);
            }

            return "risque=" + std::to_string(std::clamp(risk, 0, 100));
        }

    private:
        wifi::WeatherService& weather_;
    };

} // namespace companion::tools
