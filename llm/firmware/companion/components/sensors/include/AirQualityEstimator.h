// ============================================================================
// AirQualityEstimator.h — De la résistance du capteur à « bas / moyen / haut »
// ============================================================================
// Le capteur de gaz ne mesure pas un polluant précis. Il donne une RÉSISTANCE :
// sa plaque chauffée conduit mieux le courant quand l'air contient des composés
// organiques volatils (COV : solvants, cuisine, haleine, parfum…). Donc :
//   résistance HAUTE = air propre ; résistance BASSE = air chargé.
//
// La valeur absolue ne veut rien dire : elle change d'une puce à l'autre et avec
// l'âge du capteur. On raisonne donc en RELATIF :
//   - la « référence » est la plus haute résistance vue, c'est-à-dire l'air le
//     plus propre que ce capteur ait connu ;
//   - le niveau vient du rapport entre la mesure et cette référence.
// La référence baisse très lentement avec le temps, pour suivre le vieillissement
// du capteur et oublier un pic isolé.
//
// LIMITES, à connaître :
//   - les seuils (kMediumBelow, kHighBelow) viennent d'une seule journée de mesures
//     dans une seule pièce : à ajuster en observant le capteur plus longtemps ;
//   - si le capteur n'a jamais connu d'air propre, sa référence est fausse et il
//     annonce « bas » à tort. Aérer une fois en grand la règle.
//
// Classe sans matériel : on lui donne des nombres, elle rend un niveau.
// ============================================================================
#pragma once

namespace companion::sensors {

    // Les trois niveaux que le modèle connaît (champ « cov » du corpus).
    enum class AirLevel
    {
        Low,      // « bas »   : air propre
        Medium,   // « moyen »
        High,     // « haut »  : air chargé, il faut aérer
    };

    // Le mot du corpus pour un niveau : "bas", "moyen" ou "haut".
    const char* ToCorpusWord(AirLevel level);

    class AirQualityEstimator
    {
    public:
        // Sous ce rapport mesure / référence, l'air est « moyen », puis « haut ».
        // Relevés qui ont servi à les placer (un capteur, une pièce, une journée) :
        //   - pièce vide toute une nuit : rapport de 0,96 à 1 ;
        //   - préparation d'un repas puis dîner dans la pièce : rapport descendu à 0,79 ;
        //   - pièce restée fermée des heures : de 0,57 à 0,64, remonté de 45 % en aérant ;
        //   - retour à l'air de la pièce après une aération : 0,83. Un seuil « moyen » plus
        //     haut que 0,80 classerait donc « moyen » toute pièce fermée, même saine.
        static constexpr float kMediumBelow = 0.80f;
        static constexpr float kHighBelow = 0.55f;

        // Nombre de mesures ignorées après la mise sous tension : le capteur de gaz met
        // quelques minutes à se stabiliser, et ses premières valeurs sont trop basses.
        static constexpr int kWarmupReadings = 30;

        // Ce que la référence perd à chaque mesure. Avec une mesure toutes les 10 secondes,
        // elle met environ une journée à baisser de moitié.
        static constexpr float kDecayPerReading = 0.99992f;

        // Reprend une référence gardée d'une session précédente (0 = aucune).
        void SetBaseline(float ohms) { baseline_ = ohms > 0.0f ? ohms : 0.0f; }
        float Baseline() const { return baseline_; }

        // Prend en compte une nouvelle mesure et rend le niveau courant.
        AirLevel Update(float ohms);

        AirLevel Level() const { return level_; }

        // false pendant la période de stabilisation : le niveau rendu est alors « bas »
        // par défaut, faute de mieux.
        bool IsWarm() const { return readings_ >= kWarmupReadings; }

    private:
        float baseline_ = 0.0f;
        int readings_ = 0;
        AirLevel level_ = AirLevel::Low;
    };

} // namespace companion::sensors
