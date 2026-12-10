// ============================================================================
// AlarmClock.cpp — Le réveil : quand sonner, quand se taire
// ============================================================================
#include "AlarmClock.h"

#include <algorithm>

namespace companion::tools {

    namespace {
        constexpr int64_t kDay = 24 * 3600;

        // Le numéro du jour d'une heure locale. La division entière de C++ arrondit vers
        // zéro ; pour une date d'avant 1970 (nombre négatif) il faut arrondir vers le bas.
        int64_t DayOf(int64_t localSeconds)
        {
            return localSeconds >= 0 ? localSeconds / kDay : -((-localSeconds + kDay - 1) / kDay);
        }
    }

    void AlarmClock::Set(const AlarmSettings& settings)
    {
        settings_ = settings;
        settings_.hour = std::clamp(settings_.hour, 0, 23);
        settings_.minute = std::clamp(settings_.minute, 0, 59);
        settings_.days &= 0x7F;   // sept jours, sept bits
        ringing_ = false;
        snoozeUntil_ = 0;
    }

    int AlarmClock::Weekday(int64_t localSeconds)
    {
        // Le 1er janvier 1970 (jour numéro 0) était un jeudi : le jour 3 d'une semaine
        // qui commence le lundi.
        const int64_t shifted = DayOf(localSeconds) + 3;
        return static_cast<int>(((shifted % 7) + 7) % 7);
    }

    bool AlarmClock::InstantOn(int64_t day, int64_t& instant) const
    {
        const int weekday = Weekday(day * kDay);
        if ((settings_.days & (1 << weekday)) == 0)
        {
            return false;
        }

        instant = day * kDay + settings_.hour * 3600 + settings_.minute * 60;
        return true;
    }

    AlarmEvent AlarmClock::Update(int64_t localSeconds)
    {
        // Le premier appel ne fait que retenir l'heure : sans heure précédente, on ne
        // peut pas dire qu'une heure « vient d'être franchie ».
        const int64_t previous = started_ ? previous_ : localSeconds;
        started_ = true;
        previous_ = localSeconds;

        if (ringing_)
        {
            if (localSeconds - ringStart_ >= kRingSeconds)
            {
                ringing_ = false;
                return AlarmEvent::Timeout;
            }

            return AlarmEvent::None;
        }

        // Un report en attente : il sonne dès que son heure est atteinte.
        if (snoozeUntil_ != 0)
        {
            if (localSeconds < snoozeUntil_)
            {
                return AlarmEvent::None;
            }

            snoozeUntil_ = 0;
            ringing_ = true;
            ringStart_ = localSeconds;
            return AlarmEvent::Ring;
        }

        if (!settings_.enabled)
        {
            return AlarmEvent::None;
        }

        // L'heure réglée d'aujourd'hui a-t-elle été franchie entre l'appel précédent et
        // celui-ci, et depuis moins d'une minute ? (Un saut d'horloge de plusieurs heures,
        // à la réception de l'heure par le réseau, ne doit rien faire sonner.)
        int64_t instant = 0;
        if (InstantOn(DayOf(localSeconds), instant) && previous < instant && instant <= localSeconds &&
            localSeconds - instant < kLateSeconds)
        {
            ringing_ = true;
            ringStart_ = localSeconds;
            return AlarmEvent::Ring;
        }

        return AlarmEvent::None;
    }

    void AlarmClock::Stop()
    {
        ringing_ = false;
        snoozeUntil_ = 0;
    }

    void AlarmClock::Snooze(int64_t localSeconds)
    {
        ringing_ = false;
        snoozeUntil_ = localSeconds + kSnoozeSeconds;
    }

    bool AlarmClock::Next(int64_t localSeconds, int64_t& nextLocalSeconds) const
    {
        if (snoozeUntil_ != 0)
        {
            nextLocalSeconds = snoozeUntil_;
            return true;
        }

        if (!settings_.enabled)
        {
            return false;
        }

        // Aujourd'hui si l'heure n'est pas passée, sinon le premier jour coché des sept suivants.
        const int64_t today = DayOf(localSeconds);
        for (int64_t day = today; day <= today + 7; day++)
        {
            int64_t instant = 0;
            if (InstantOn(day, instant) && instant > localSeconds)
            {
                nextLocalSeconds = instant;
                return true;
            }
        }

        return false;   // aucun jour coché
    }

} // namespace companion::tools
