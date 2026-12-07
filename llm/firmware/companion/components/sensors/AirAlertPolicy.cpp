// ============================================================================
// AirAlertPolicy.cpp — Quand la carte doit-elle prévenir d'elle-même ?
// ============================================================================
#include "AirAlertPolicy.h"

namespace companion::sensors {

    const char* ToLogWord(AirSituation situation)
    {
        switch (situation)
        {
        case AirSituation::Charged: return "charge";
        case AirSituation::Dry:     return "sec";
        case AirSituation::Humid:   return "humide";
        case AirSituation::Hot:     return "chaud";
        case AirSituation::Cold:    return "froid";
        default:                    return "rien";
        }
    }

    AirSituation AirAlertPolicy::Classify(int temperature, int humidity, AirLevel air)
    {
        // Même ordre que dans le corpus : la première règle qui s'applique l'emporte.
        if (air == AirLevel::High)
        {
            return AirSituation::Charged;
        }

        if (humidity < kDryBelow)
        {
            return AirSituation::Dry;
        }

        if (humidity > kHumidAbove)
        {
            return AirSituation::Humid;
        }

        if (temperature >= kHotFrom)
        {
            return AirSituation::Hot;
        }

        return temperature <= kColdUpTo ? AirSituation::Cold : AirSituation::Fine;
    }

    bool AirAlertPolicy::Update(int temperature, int humidity, AirLevel air, int64_t nowSeconds)
    {
        // 1. La situation dure-t-elle ? On compte les mesures de suite qui disent la même chose.
        const AirSituation situation = Classify(temperature, humidity, air);
        if (situation == current_)
        {
            streak_++;
        }
        else
        {
            current_ = situation;
            streak_ = 1;
        }

        if (situation == AirSituation::Fine || streak_ < settings_.confirmReadings)
        {
            return false;
        }

        // 2. Est-ce le moment ? Pas juste après le démarrage, pas trop près de la dernière
        //    alerte, et encore moins s'il s'agit de redire la même chose.
        if (nowSeconds < settings_.quietAfterBootSeconds)
        {
            return false;
        }

        if (lastAlertAt_ >= 0)
        {
            const int64_t elapsed = nowSeconds - lastAlertAt_;
            const int gap = situation == lastAlert_ ? settings_.sameSituationGapSeconds : settings_.minGapSeconds;
            if (elapsed < gap)
            {
                return false;
            }
        }

        lastAlert_ = situation;
        lastAlertAt_ = nowSeconds;
        return true;
    }

} // namespace companion::sensors
