// ============================================================================
// PressureTool.h — L'outil get_pressure, branché sur le baromètre de la carte
// ============================================================================
// Même principe que EnvironmentTool.h : une fine enveloppe autour d'un service.
// Elle rend au modèle la tendance de la pression sur les trois dernières heures,
// par exemple « tendance=baisse ». Les cinq mots possibles sont ceux du baromètre
// (PressureTrend) : chute, baisse, stable, hausse, bond.
//
// Si la tendance n'est pas encore connue (moins d'une heure de mesures depuis le
// démarrage, ou capteur absent), l'outil rend un texte vide. L'orchestrateur le
// refuse et la demande échoue proprement : c'est main.cpp qui affiche alors une
// phrase adaptée.
// ============================================================================
#pragma once

#include <string>
#include <string_view>

#include "EnvironmentService.h"
#include "ITool.h"
#include "PressureTrend.h"

namespace companion::tools {

    class PressureTool final : public agents::ITool
    {
    public:
        explicit PressureTool(sensors::EnvironmentService& environment) : environment_(environment) {}
        std::string_view Name() const override { return "get_pressure"; }
        std::string Execute(std::string_view /*argument*/) override
        {
            const sensors::PressureTendency tendency = environment_.Barometer().Tendency();
            if (tendency == sensors::PressureTendency::Unknown)
            {
                return "";
            }

            return std::string("tendance=") + sensors::ToCorpusWord(tendency);
        }

    private:
        sensors::EnvironmentService& environment_;
    };

} // namespace companion::tools
