// ============================================================================
// PressureTrend.cpp — Le baromètre : moyennes par tranche et calcul de la tendance
// ============================================================================
#include "PressureTrend.h"

#include <cmath>

namespace companion::sensors {

    namespace {
        // Hors de cette plage, ce n'est pas une pression d'air sur Terre : 30 000 pascals
        // correspondent au sommet de l'Everest, 110 000 dépassent tous les records.
        constexpr float kMinPascals = 30000.0f;
        constexpr float kMaxPascals = 110000.0f;

        constexpr float kPascalsPerHpa = 100.0f;
        constexpr float kThreeHoursInSlots = 36.0f;
    }

    void PressureTrend::Add(int64_t seconds, float pascals)
    {
        if (!(pascals >= kMinPascals && pascals <= kMaxPascals))
        {
            return;
        }

        const int64_t slot = seconds / kSlotSeconds;
        if (slotIndex_ < 0)
        {
            slotIndex_ = slot;
        }

        if (slot != slotIndex_)
        {
            // La tranche en cours est terminée : on range sa moyenne.
            if (samples_ > 0)
            {
                Push(static_cast<float>(sum_ / samples_));
            }

            // Un trou de plus de trois heures (capteur muet) : les anciennes valeurs ne
            // disent plus rien de la tendance actuelle, on repart de zéro. Un trou plus
            // court est accepté tel quel ; la tendance sera un peu faussée, pas absurde.
            if (slot - slotIndex_ > kSlots)
            {
                count_ = 0;
                next_ = 0;
            }

            slotIndex_ = slot;
            sum_ = 0.0;
            samples_ = 0;
        }

        sum_ += pascals;
        ++samples_;
    }

    void PressureTrend::Push(float value)
    {
        slots_[next_] = value;
        next_ = (next_ + 1) % kSlots;
        if (count_ < kSlots)
        {
            ++count_;
        }
    }

    float PressureTrend::SlotAt(int index) const
    {
        // Tant que le tableau n'est pas plein, la plus ancienne valeur est en case 0 ;
        // ensuite, c'est celle que la prochaine écriture va remplacer.
        const int oldest = count_ < kSlots ? 0 : next_;
        return slots_[(oldest + index) % kSlots];
    }

    float PressureTrend::CurrentHpa() const
    {
        // De préférence la tranche en cours (la plus fraîche), sinon la dernière rangée.
        if (samples_ > 0)
        {
            return static_cast<float>(sum_ / samples_) / kPascalsPerHpa;
        }

        return count_ > 0 ? SlotAt(count_ - 1) / kPascalsPerHpa : 0.0f;
    }

    int PressureTrend::SpanMinutes() const
    {
        // "count_" valeurs espacées de 5 minutes couvrent (count_ - 1) intervalles.
        return count_ > 1 ? (count_ - 1) * (kSlotSeconds / 60) : 0;
    }

    bool PressureTrend::ChangePerThreeHours(float& hpa) const
    {
        const int minutes = SpanMinutes();
        if (minutes < kMinimumMinutes)
        {
            return false;
        }

        // On compare deux moyennes de tranches TERMINÉES : la tranche en cours, encore
        // incomplète, est plus bruitée.
        const float change = (SlotAt(count_ - 1) - SlotAt(0)) / kPascalsPerHpa;
        const float intervals = static_cast<float>(count_ - 1);
        hpa = change * (kThreeHoursInSlots / intervals);
        return true;
    }

    bool PressureTrend::ObservedChange(float& hpa) const
    {
        if (SpanMinutes() < kMinimumMinutes)
        {
            return false;
        }

        hpa = (SlotAt(count_ - 1) - SlotAt(0)) / kPascalsPerHpa;
        return true;
    }

    PressureTendency PressureTrend::Tendency() const
    {
        float change = 0.0f;
        if (!ChangePerThreeHours(change))
        {
            return PressureTendency::Unknown;
        }

        const float size = std::fabs(change);
        if (size < kSteadyBelow)
        {
            return PressureTendency::Steady;
        }

        if (change < 0.0f)
        {
            return size >= kFastFrom ? PressureTendency::FallingFast : PressureTendency::Falling;
        }

        return size >= kFastFrom ? PressureTendency::RisingFast : PressureTendency::Rising;
    }

    const char* ToCorpusWord(PressureTendency tendency)
    {
        switch (tendency)
        {
            case PressureTendency::FallingFast: return "chute";
            case PressureTendency::Falling:     return "baisse";
            case PressureTendency::Steady:      return "stable";
            case PressureTendency::Rising:      return "hausse";
            case PressureTendency::RisingFast:  return "bond";
            default:                            return "";
        }
    }

    bool PressureAlertPolicy::Update(const PressureTrend& trend, int64_t nowSeconds)
    {
        float change = 0.0f;
        if (!trend.ObservedChange(change) || change > -settings_.dropHpa)
        {
            return false;   // pas encore assez de mesures, ou pas assez de baisse
        }

        if (lastAlertAt_ >= 0 && nowSeconds - lastAlertAt_ < settings_.gapSeconds)
        {
            return false;   // déjà dit pour cet épisode
        }

        lastAlertAt_ = nowSeconds;
        return true;
    }

} // namespace companion::sensors
