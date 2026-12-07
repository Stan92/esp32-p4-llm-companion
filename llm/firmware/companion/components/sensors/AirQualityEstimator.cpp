// ============================================================================
// AirQualityEstimator.cpp — De la résistance du capteur à « bas / moyen / haut »
// ============================================================================
#include "AirQualityEstimator.h"

namespace companion::sensors {

    const char* ToCorpusWord(AirLevel level)
    {
        switch (level)
        {
        case AirLevel::Medium: return "moyen";
        case AirLevel::High:   return "haut";
        default:               return "bas";
        }
    }

    AirLevel AirQualityEstimator::Update(float ohms)
    {
        if (ohms <= 0.0f)
        {
            return level_;   // mesure absurde : on garde le niveau précédent
        }

        if (readings_ < kWarmupReadings)
        {
            // Stabilisation : ces mesures ne servent ni à la référence ni au niveau.
            readings_++;
            level_ = AirLevel::Low;
            return level_;
        }

        // La référence : elle s'érode un peu à chaque mesure, et remonte d'un coup dès
        // qu'une mesure la dépasse (un air plus propre que tout ce qu'on avait vu).
        baseline_ *= kDecayPerReading;
        if (ohms > baseline_)
        {
            baseline_ = ohms;
        }

        const float ratio = ohms / baseline_;
        if (ratio < kHighBelow)
        {
            level_ = AirLevel::High;
        }
        else if (ratio < kMediumBelow)
        {
            level_ = AirLevel::Medium;
        }
        else
        {
            level_ = AirLevel::Low;
        }

        return level_;
    }

} // namespace companion::sensors
