// ============================================================================
// EnvironmentHistory.h — Les mesures des dernières 24 heures
// ============================================================================
// Un « tampon circulaire » : un tableau de taille fixe dans lequel on écrit à la
// suite ; arrivé au bout, on repart du début en écrasant la plus ancienne valeur.
// Il garde donc toujours les N dernières mesures, sans jamais grossir ni rien
// déplacer. Comparaison C# : une Queue<T> bornée, dont on retirerait le plus
// ancien élément avant chaque ajout une fois pleine.
//
// Une mesure toutes les 5 minutes pendant 24 heures : 288 mesures de 12 octets,
// soit moins de 4 Ko. Cet historique vit en mémoire vive : il sert à dessiner les
// courbes. Il est vide au démarrage ; c'est HistoryStore, le journal gardé en
// mémoire flash, qui permet de le remplir à nouveau avec les mesures d'avant.
//
// Classe sans matériel.
// ============================================================================
#pragma once

#include <array>
#include <cstdint>

namespace companion::sensors {

    // Une mesure gardée dans l'historique, en entiers pour prendre peu de place.
    struct HistorySample
    {
        // La date de la mesure : secondes écoulées depuis le 1er janvier 1970, heure
        // universelle (≈ DateTimeOffset.ToUnixTimeSeconds()). 0 = heure inconnue : la
        // carte n'a pas de pile, elle n'a l'heure qu'une fois connectée au Wi-Fi.
        uint32_t epochSeconds = 0;
        int16_t temperatureTenths = 0;   // dixièmes de degré : 235 = 23,5 degrés
        int16_t humidity = 0;            // pour cent
        int16_t gasHundredOhms = 0;      // centaines d'ohms : 230 = 23 kilo-ohms ; 0 = mesure absente
        uint16_t pressureTenths = 0;     // dixièmes d'hectopascal : 10132 = 1013,2 hPa ; 0 = mesure absente
    };

    class EnvironmentHistory
    {
    public:
        // 24 heures à raison d'une mesure toutes les 5 minutes.
        static constexpr int kCapacity = 288;

        // Ajoute une mesure ; la plus ancienne disparaît si l'historique est plein.
        void Add(const HistorySample& sample);

        // Nombre de mesures gardées (de 0 à kCapacity).
        int Count() const { return count_; }

        // La mesure numéro "index", 0 étant la PLUS ANCIENNE et Count() - 1 la plus récente.
        const HistorySample& At(int index) const;

    private:
        std::array<HistorySample, kCapacity> samples_ = {};
        int next_ = 0;    // la case où ira la prochaine mesure
        int count_ = 0;
    };

} // namespace companion::sensors
