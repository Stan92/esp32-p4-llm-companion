// ============================================================================
// PomodoroService.cpp — Le Pomodoro de la carte
// ============================================================================
#include "PomodoroService.h"

#include <algorithm>   // std::clamp

#include "esp_timer.h" // esp_timer_get_time() : microsecondes depuis le démarrage

namespace companion::tools {

    namespace {

        constexpr int64_t kMicrosPerSecond = 1'000'000;   // l'apostrophe sépare les milliers (≈ 1_000_000 en C#)

        // Les durées que le modèle a vues à l'entraînement, en minutes.
        constexpr int kMinMinutes = 15;
        constexpr int kMaxMinutes = 60;

        // La règle classique : une longue pause tous les 4 Pomodoros.
        constexpr int kLongPauseEvery = 4;
        constexpr int kLongPauseMinutes = 15;
        constexpr int kShortPauseMinutes = 5;

    } // namespace

    PomodoroService::PomodoroService(int secondsPerMinute)
        : secondsPerMinute_(secondsPerMinute > 0 ? secondsPerMinute : 60)
    {
    }

    int PomodoroService::Start(int minutes)
    {
        // std::clamp(valeur, min, max) : ramène la valeur dans l'intervalle (≈ Math.Clamp).
        const int duration = std::clamp(minutes, kMinMinutes, kMaxMinutes);

        // static_cast<int64_t> : le calcul se fait sur 64 bits. Sur 32 bits, 60 minutes en
        // microsecondes (3,6 milliards) déborderaient.
        endMicros_ = esp_timer_get_time() + static_cast<int64_t>(duration) * secondsPerMinute_ * kMicrosPerSecond;
        state_ = State::Running;
        return completed_;
    }

    PomodoroService::StopResult PomodoroService::Stop()
    {
        // Le temps est peut-être écoulé sans que Poll() l'ait encore vu : on regarde l'horloge.
        if (state_ == State::Running && esp_timer_get_time() >= endMicros_)
        {
            state_ = State::Finished;
        }

        const bool finished = state_ == State::Finished;
        state_ = State::Idle;

        if (!finished)
        {
            return {false, completed_, 0};   // interrompu : rien n'est compté
        }

        completed_++;
        const int pause = completed_ % kLongPauseEvery == 0 ? kLongPauseMinutes : kShortPauseMinutes;
        return {true, completed_, pause};
    }

    int PomodoroService::RemainingSeconds() const
    {
        if (state_ != State::Running)
        {
            return 0;
        }

        const int64_t remaining = endMicros_ - esp_timer_get_time();
        if (remaining <= 0)
        {
            return 0;
        }

        // Arrondi au-dessus : tant qu'il reste une fraction de seconde, on affiche « 1 ».
        return static_cast<int>((remaining + kMicrosPerSecond - 1) / kMicrosPerSecond);
    }

    bool PomodoroService::Poll()
    {
        if (state_ == State::Running && esp_timer_get_time() >= endMicros_)
        {
            // Il passe à « terminé » ; c'est Stop() qui le comptera.
            state_ = State::Finished;
            return true;
        }

        return false;
    }

} // namespace companion::tools
