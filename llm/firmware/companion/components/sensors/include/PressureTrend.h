// ============================================================================
// PressureTrend.h — Le baromètre : la pression monte-t-elle ou baisse-t-elle ?
// ============================================================================
// La valeur de la pression, seule, dit peu de chose : elle dépend de l'altitude
// (environ 12 pascals de moins par mètre). Ce qui annonce le temps, c'est son
// ÉVOLUTION sur quelques heures :
//   - elle baisse  : une perturbation approche, le temps se dégrade ;
//   - elle monte   : le temps s'améliore ;
//   - elle ne bouge pas : pas de changement à attendre.
// C'est le principe du baromètre à aiguille accroché au mur, qu'on tapotait pour
// voir de quel côté partait l'aiguille.
//
// Cette classe garde donc les pressions des trois dernières heures et rend la
// variation, ramenée à « hectopascals par trois heures », l'unité habituelle des
// marins et des bulletins.
//
// Comment elle range les mesures :
//   - le capteur donne une pression toutes les 10 secondes, avec un peu de bruit ;
//   - on en fait la MOYENNE par tranche de 5 minutes : le bruit s'efface, et trois
//     heures tiennent en 36 valeurs ;
//   - la tendance compare la tranche la plus récente à la plus ancienne gardée.
//
// LIMITES, à connaître :
//   - les seuils (kSteadyBelow, kFastFrom) sont ceux en usage dans les bulletins
//     marins ; ils n'ont pas été réglés en observant ce capteur ;
//   - l'historique est en mémoire vive : il repart de zéro au redémarrage, et la
//     tendance n'est rendue qu'après kMinimumMinutes de mesures ;
//   - un baromètre ne prévoit qu'à quelques heures, et se trompe : une baisse
//     n'apporte pas toujours la pluie.
//
// Classe sans matériel ni horloge : on lui donne l'heure et la pression, elle rend
// une tendance. Elle s'essaie donc sur PC.
// ============================================================================
#pragma once

#include <array>
#include <cstdint>

namespace companion::sensors {

    // Les cinq réponses possibles, de la plus mauvaise nouvelle à la meilleure.
    enum class PressureTendency
    {
        Unknown,       // pas encore assez de mesures
        FallingFast,   // baisse rapide : dégradation marquée, coup de vent possible
        Falling,       // baisse : le temps se dégrade
        Steady,        // stable
        Rising,        // hausse : le temps s'améliore
        RisingFast,    // hausse rapide : amélioration nette, souvent avec du vent
    };

    class PressureTrend
    {
    public:
        // Durée d'une tranche, et nombre de tranches gardées : 36 x 5 minutes = 3 heures.
        static constexpr int kSlotSeconds = 300;
        static constexpr int kSlots = 37;   // 37 valeurs pour 36 intervalles

        // En dessous de cette durée d'observation, la tendance n'est pas rendue : sur
        // quelques minutes, on ne mesurerait que le bruit du capteur.
        static constexpr int kMinimumMinutes = 60;

        // Variation en hectopascals par trois heures, en valeur absolue :
        //   moins de kSteadyBelow  : stable ;
        //   kFastFrom ou plus      : rapide.
        static constexpr float kSteadyBelow = 1.6f;
        static constexpr float kFastFrom = 3.6f;

        // Ajoute une mesure.
        //   seconds : une horloge qui avance sans jamais reculer (le temps écoulé depuis
        //             le démarrage convient ; l'heure du jour, non : elle peut être
        //             corrigée par le réseau) ;
        //   pascals : la pression. Une valeur aberrante (hors de 30 000 à 110 000) est
        //             ignorée.
        void Add(int64_t seconds, float pascals);

        // La dernière pression moyenne connue, en hectopascals ; 0 s'il n'y en a pas.
        float CurrentHpa() const;

        // Durée couverte par les mesures gardées, en minutes (0 à 180).
        int SpanMinutes() const;

        // Variation en hectopascals par trois heures (négative = baisse). Si moins de trois
        // heures sont connues, la variation observée est prolongée au même rythme.
        // Renvoie false tant que kMinimumMinutes ne sont pas écoulées.
        bool ChangePerThreeHours(float& hpa) const;

        // La tendance, d'après ChangePerThreeHours et les deux seuils.
        PressureTendency Tendency() const;

    private:
        // Les moyennes des tranches terminées, de la plus ancienne à la plus récente,
        // dans un tableau circulaire (≈ une file de taille fixe).
        std::array<float, kSlots> slots_ = {};
        int next_ = 0;
        int count_ = 0;

        // La tranche en cours : somme et nombre de mesures, pour en faire la moyenne.
        int64_t slotIndex_ = -1;   // numéro de la tranche en cours (secondes / kSlotSeconds)
        double sum_ = 0.0;
        int samples_ = 0;

        float SlotAt(int index) const;   // 0 = la plus ancienne
        void Push(float value);
    };

    // Le mot du corpus pour une tendance : "chute" (baisse rapide), "baisse", "stable",
    // "hausse", "bond" (hausse rapide) ; "" pour Unknown. Un seul mot à chaque fois, sans
    // tiret bas : le format des demandes ne l'accepte pas dans une valeur.
    const char* ToCorpusWord(PressureTendency tendency);

} // namespace companion::sensors
