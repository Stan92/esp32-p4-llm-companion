// ============================================================================
// EnvironmentHistory.cpp — Les mesures des dernières 24 heures
// ============================================================================
#include "EnvironmentHistory.h"

namespace companion::sensors {

    void EnvironmentHistory::Add(const HistorySample& sample)
    {
        samples_[next_] = sample;

        // « % » est le reste de la division : arrivé à kCapacity, l'indice revient à 0.
        next_ = (next_ + 1) % kCapacity;
        if (count_ < kCapacity)
        {
            count_++;
        }
    }

    const HistorySample& EnvironmentHistory::At(int index) const
    {
        // Tant que le tableau n'est pas plein, la plus ancienne mesure est en case 0.
        // Une fois plein, c'est celle que la prochaine écriture va écraser : la case next_.
        const int oldest = count_ < kCapacity ? 0 : next_;
        return samples_[(oldest + index) % kCapacity];
    }

} // namespace companion::sensors
