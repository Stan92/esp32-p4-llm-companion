// ============================================================================
// RealTools.h — Les outils du Pomodoro
// ============================================================================
// Chaque classe est une fine enveloppe : elle traduit l'appel écrit par le
// modèle (« start_pomodoro(25) ») en appel de méthode sur le service, et le
// résultat en texte au format des champs (« pomodoros=2 »).
//
// RÈGLE IMPORTANTE : BORNER les valeurs rendues au modèle. Il n'a vu à
// l'entraînement que certaines plages (jusqu'à 10 Pomodoros). Hors de ces
// plages, il répond faux sans prévenir. Le service garde la vraie valeur ;
// l'outil en rend une version bornée.
//
// Les autres outils de la carte ont chacun leur fichier : WeatherTool.h
// (get_weather), EnvironmentTool.h (read_environment), ForecastTools.h
// (get_forecast, get_rain).
//
// Tout est dans ce .h (méthodes « inline ») : chaque outil tient en quelques lignes.
// ============================================================================
#pragma once

#include <algorithm>     // std::min
#include <charconv>      // std::from_chars : texte → nombre, sans exception ni allocation
#include <string>
#include <string_view>

#include "ITool.h"
#include "PomodoroService.h"

namespace companion::tools {

    // Plus grand nombre de Pomodoros vu par le modèle à l'entraînement
    // (PomodoroStartIntent et PomodoroStopIntent, côté PC).
    inline constexpr int kMaxPomodorosReported = 10;

    // Lit l'argument d'un appel ("25") comme un entier. Renvoie "fallback" s'il n'est pas lisible.
    // (La grammaire garantit déjà des chiffres ; ceci est la ceinture en plus des bretelles.)
    inline int ParseMinutes(std::string_view argument, int fallback)
    {
        int value = 0;
        // from_chars(début, fin, destination) : ≈ int.TryParse. "ec" vaut std::errc() si tout va bien.
        const auto [end, ec] = std::from_chars(argument.data(), argument.data() + argument.size(), value);
        return ec == std::errc() && end == argument.data() + argument.size() ? value : fallback;
    }

    // start_pomodoro(min) : lance un Pomodoro, rend le nombre de Pomodoros déjà terminés.
    class StartPomodoroTool final : public agents::ITool
    {
    public:
        // "explicit" : interdit les conversions implicites vers cette classe.
        // Le service est reçu par RÉFÉRENCE : l'outil ne le possède pas, il s'en sert.
        explicit StartPomodoroTool(PomodoroService& pomodoro) : pomodoro_(pomodoro) {}
        std::string_view Name() const override { return "start_pomodoro"; }
        std::string Execute(std::string_view argument) override
        {
            const int done = pomodoro_.Start(ParseMinutes(argument, 25));
            return "pomodoros=" + std::to_string(std::min(done, kMaxPomodorosReported));
        }

    private:
        PomodoroService& pomodoro_;
    };

    // stop_pomodoro() : arrête le Pomodoro. S'il est allé au bout : compteur et pause proposée.
    class StopPomodoroTool final : public agents::ITool
    {
    public:
        explicit StopPomodoroTool(PomodoroService& pomodoro) : pomodoro_(pomodoro) {}
        std::string_view Name() const override { return "stop_pomodoro"; }
        std::string Execute(std::string_view /*argument*/) override
        {
            const PomodoroService::StopResult result = pomodoro_.Stop();
            std::string text = "pomodoros=" + std::to_string(std::min(result.completed, kMaxPomodorosReported));
            if (result.finished)
            {
                // Le champ « pause » n'existe que pour un Pomodoro allé au bout : c'est sa
                // présence qui fait dire au modèle « prends 5 minutes de pause ».
                text += ";pause=" + std::to_string(result.pauseMinutes);
            }

            return text;
        }

    private:
        PomodoroService& pomodoro_;
    };

} // namespace companion::tools
