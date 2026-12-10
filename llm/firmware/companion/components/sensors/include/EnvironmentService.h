// ============================================================================
// EnvironmentService.h — L'ambiance de la pièce, mesurée régulièrement
// ============================================================================
// Le service fait vivre le capteur : une mesure toutes les 10 secondes, et la
// dernière valeur toujours disponible. L'outil read_environment ne parle jamais
// au capteur : il demande au service ce qu'il sait. (Même séparation que pour le
// Pomodoro : le service d'un côté, l'outil de l'autre.)
//
// Pourquoi mesurer en continu, et pas à la demande ?
//   - le capteur de gaz n'est fiable que s'il chauffe à un rythme RÉGULIER ;
//   - la référence « air propre » se construit en observant la pièce dans la durée ;
//   - la réponse à une tuile est immédiate : la valeur est déjà là.
//
// Aucune tâche supplémentaire : Tick() est appelée environ une fois par seconde
// par la tâche du LLM, et ne bloque jamais (elle lance la mesure à un passage, lit
// le résultat à un passage suivant). Tout se passe donc dans une seule tâche :
// pas de verrou à prévoir.
// ============================================================================
#pragma once

#include <cstdint>

#include "driver/i2c_master.h"
#include "nvs.h"

#include "AirQualityEstimator.h"
#include "Bme680.h"
#include "PressureTrend.h"

namespace companion::sensors {

    // L'ambiance, arrondie : ce dont le reste du programme a besoin.
    struct Environment
    {
        int temperature = 0;                  // degrés Celsius, arrondis
        int temperatureTenths = 0;            // la même, en dixièmes de degré (pour les courbes)
        int humidity = 0;                     // pour cent
        AirLevel air = AirLevel::Low;
        float gasOhms = 0.0f;                 // la mesure brute de gaz (pour les logs et le réglage)
        float pressureHpa = 0.0f;             // pression à l'endroit du capteur, en hectopascals ; 0 = inconnue
    };

    class EnvironmentService
    {
    public:
        // Une mesure toutes les 10 secondes.
        static constexpr int kPeriodSeconds = 10;

        // Au-delà de cet âge, une mesure n'est plus rendue : le capteur ne répond plus.
        static constexpr int kMaxAgeSeconds = 60;

        // Correction ajoutée à la température mesurée, en degrés. La puce chauffe un peu
        // (sa plaque, son régulateur) et lit donc trop haut. 0 tant que l'écart n'a pas été
        // mesuré avec un thermomètre posé à côté ; mettre par exemple -1.5 ensuite.
        static constexpr float kTemperatureOffset = 0.0f;

        // Cherche le capteur et reprend la référence « air propre » gardée en mémoire
        // permanente. Renvoie false si le capteur est absent : le service reste alors muet.
        bool Init(i2c_master_bus_handle_t bus);

        bool IsReady() const { return sensor_.IsReady(); }

        // À appeler régulièrement (une fois par seconde ou plus souvent). Ne bloque pas.
        // Renvoie true quand une NOUVELLE mesure vient d'être prise.
        bool Tick();

        // La dernière ambiance connue. Renvoie false s'il n'y en a pas de récente
        // (capteur absent, ou muet depuis kMaxAgeSeconds) ; l'échec est alors compté.
        bool Get(Environment& environment);

        // Nombre d'appels à Get() restés sans réponse depuis le démarrage. Permet à
        // l'appelant de savoir que c'est le capteur qui a manqué pendant une demande.
        int Failures() const { return failures_; }

        // Âge de la dernière mesure, en secondes ; -1 s'il n'y en a jamais eu.
        int AgeSeconds() const;

        // true tant que le capteur de gaz se stabilise (premières minutes).
        bool IsWarmingUp() const { return !estimator_.IsWarm(); }

        float Baseline() const { return estimator_.Baseline(); }

        // Le baromètre : il reçoit la pression de chaque mesure. La tendance n'est connue
        // qu'une heure après le démarrage.
        const PressureTrend& Barometer() const { return barometer_; }

    private:
        void SaveBaselineIfNeeded(int64_t now);

        Bme680 sensor_;
        AirQualityEstimator estimator_;
        PressureTrend barometer_;

        Environment last_;
        bool hasReading_ = false;
        int64_t lastReadingAt_ = 0;     // heure de la dernière mesure réussie (microsecondes)

        bool measuring_ = false;        // une mesure est lancée, son résultat est attendu
        int64_t triggeredAt_ = 0;       // heure du dernier lancement
        int ambient_ = 25;              // dernière température connue, pour la consigne de chauffe

        int failures_ = 0;

        nvs_handle_t nvs_ = 0;
        bool nvsOpened_ = false;
        float savedBaseline_ = 0.0f;
        int64_t savedAt_ = 0;
    };

} // namespace companion::sensors
