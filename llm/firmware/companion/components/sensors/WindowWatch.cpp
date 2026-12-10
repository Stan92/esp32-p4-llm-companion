// ============================================================================
// WindowWatch.cpp — La fenêtre est-elle restée ouverte ?
// ============================================================================
#include "WindowWatch.h"

#include <algorithm>

namespace companion::sensors {

    namespace {
        // Hors de cette plage, ce n'est pas la température d'une pièce : mesure ignorée.
        constexpr float kMinCelsius = -40.0f;
        constexpr float kMaxCelsius = 85.0f;

        // Au-delà de ce nombre de minutes sans mesure (capteur muet), les anciennes
        // moyennes ne se comparent plus aux nouvelles : on les oublie.
        constexpr int kMaxGapMinutes = 2;

        // « La pièce se réchauffe » : au moins 0,3 degré gagné en cinq minutes. Fenêtres
        // fermées et pièce calme, la température ne bouge pas autant.
        constexpr int kRisingMinutes = 5;
        constexpr float kRisingDegrees = 0.3f;
    }

    WindowEvent WindowWatch::Add(int64_t seconds, float celsius)
    {
        if (!(celsius >= kMinCelsius && celsius <= kMaxCelsius))
        {
            return WindowEvent::None;
        }

        const int64_t minute = seconds / 60;
        if (minuteIndex_ < 0)
        {
            minuteIndex_ = minute;
        }

        WindowEvent event = WindowEvent::None;
        if (minute != minuteIndex_)
        {
            // La minute en cours est terminée : on range sa moyenne et on décide.
            if (samples_ > 0)
            {
                Push(static_cast<float>(sum_ / samples_));
                event = Evaluate(minuteIndex_);
            }

            if (minute - minuteIndex_ > kMaxGapMinutes)
            {
                count_ = 0;   // un trou : on repart d'une série neuve
            }

            minuteIndex_ = minute;
            sum_ = 0.0;
            samples_ = 0;
        }

        sum_ += celsius;
        ++samples_;
        return event;
    }

    void WindowWatch::Push(float value)
    {
        if (count_ == kKept)
        {
            // Le tableau est plein : tout glisse d'une case et la plus ancienne sort.
            // (Seize nombres à déplacer une fois par minute : sans importance.)
            std::copy(minutes_.begin() + 1, minutes_.end(), minutes_.begin());
            --count_;
        }

        minutes_[count_++] = value;
    }

    void WindowWatch::Restart()
    {
        // À chaque changement d'état, on ne garde que la dernière moyenne : la suite se
        // compare à elle. Sans cela, une fenêtre tout juste refermée serait aussitôt revue
        // « ouverte », la température d'avant l'ouverture étant encore dans le tableau.
        minutes_[0] = minutes_[count_ - 1];
        count_ = 1;
    }

    WindowEvent WindowWatch::Evaluate(int64_t minute)
    {
        lastMinute_ = minute;
        const float latest = minutes_[count_ - 1];
        const int previous = count_ - 1;   // nombre de moyennes plus anciennes que la dernière

        if (!open_)
        {
            // Ouverte ? On compare la dernière moyenne à la PLUS HAUTE du dernier quart
            // d'heure : une chute de 5 degrés en trois minutes est ainsi vue tout de suite,
            // sans attendre que le quart d'heure soit écoulé.
            const int span = std::min(settings_.openMinutes, previous);
            if (span == 0)
            {
                return WindowEvent::None;
            }

            const float highest = *std::max_element(minutes_.begin() + previous - span, minutes_.begin() + previous);
            if (highest - latest >= settings_.openDrop)
            {
                open_ = true;
                openedMinute_ = minute;
                remindersDone_ = 0;
                before_ = highest;
                lowest_ = latest;
                lowestMinute_ = minute;
                Restart();
                return WindowEvent::Opened;
            }

            return WindowEvent::None;
        }

        // On retient la température la plus basse atteinte depuis l'ouverture, et quand.
        if (latest < lowest_)
        {
            lowest_ = latest;
            lowestMinute_ = minute;
        }

        // Refermée ? Fenêtre ouverte, la température remonte d'elle-même après la chute du
        // début, parfois de la moitié : une remontée partielle ne prouve rien. On attend
        // donc deux choses à la fois :
        //   - la pièce a regagné l'essentiel de ce qu'elle avait perdu ;
        //   - elle n'est pas redescendue plus bas depuis quelques minutes.
        const float needed = std::max(settings_.closeRise, settings_.closeShare * (before_ - lowest_));
        if (latest - lowest_ >= needed && minute - lowestMinute_ >= settings_.closeQuietMinutes)
        {
            open_ = false;
            Restart();
            return WindowEvent::Closed;
        }

        // Ni refermée ni rappelée depuis longtemps : la température s'est sans doute
        // stabilisée fenêtre ouverte, ou l'ouverture n'en était pas une. On cesse de suivre.
        const int64_t elapsed = minute - openedMinute_;
        if (elapsed >= settings_.forgetMinutes)
        {
            open_ = false;
            return WindowEvent::Closed;
        }

        // Le premier rappel au bout d'un délai, le deuxième au bout de deux, etc.
        if (remindersDone_ < settings_.reminders &&
            elapsed >= static_cast<int64_t>(remindersDone_ + 1) * settings_.reminderMinutes)
        {
            // La pièce est en train de se réchauffer : la fenêtre vient sans doute d'être
            // refermée, et la fermeture sera vue dans quelques minutes. On ne dérange pas ;
            // le rappel reste dû et sera donné si la température cesse de monter.
            if (previous >= kRisingMinutes && latest - minutes_[previous - kRisingMinutes] >= kRisingDegrees)
            {
                return WindowEvent::None;
            }

            ++remindersDone_;
            return WindowEvent::Reminder;
        }

        return WindowEvent::None;
    }

} // namespace companion::sensors
