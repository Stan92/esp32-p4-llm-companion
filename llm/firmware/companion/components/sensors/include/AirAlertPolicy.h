// ============================================================================
// AirAlertPolicy.h — Quand la carte doit-elle prévenir d'elle-même ?
// ============================================================================
// Sans cette classe, il faut appuyer sur la tuile Air pour savoir si la pièce a
// besoin d'être aérée. Avec elle, la carte regarde chaque mesure et décide si
// elle mérite une ALERTE : une phrase de conseil que personne n'a demandée.
//
// Deux questions, traitées séparément :
//
//   1. « Y a-t-il quelque chose à dire ? » — Classify() range la mesure dans une
//      situation : air chargé, air sec, air humide, trop chaud, trop froid, ou
//      rien. Ce sont LES MÊMES règles et LES MÊMES seuils que ceux du corpus
//      d'entraînement (LlmLab.DatasetGenerator/Intents/Air.cs et
//      AirConseilIntent.Classify) : ainsi la carte ne donne l'alerte que dans
//      les cas où le modèle a effectivement un conseil à formuler.
//      TOUTE MODIFICATION D'UN SEUIL SE FAIT DES DEUX CÔTÉS.
//
//   2. « Faut-il le dire maintenant ? » — Update() évite de harceler :
//        - la situation doit durer (plusieurs mesures de suite), pour ignorer
//          un pic isolé ;
//        - jamais deux alertes à moins de 30 minutes d'écart ;
//        - la MÊME situation n'est pas répétée avant 2 heures ;
//        - rien pendant les premières minutes après le démarrage.
//
// Classe sans matériel et sans horloge : on lui donne les mesures et l'heure.
// ============================================================================
#pragma once

#include <cstdint>

#include "AirQualityEstimator.h"   // AirLevel

namespace companion::sensors {

    // Les situations qui appellent un conseil, par ordre de priorité (la première qui
    // s'applique l'emporte : l'air chargé passe avant tout, puis l'humidité, puis la
    // température).
    enum class AirSituation
    {
        Fine,      // rien à signaler
        Charged,   // air chargé : il faut aérer
        Dry,       // air trop sec
        Humid,     // air trop humide
        Hot,       // trop chaud
        Cold,      // trop froid
    };

    // Un mot pour les logs : "rien", "charge", "sec", "humide", "chaud", "froid".
    const char* ToLogWord(AirSituation situation);

    class AirAlertPolicy
    {
    public:
        // --- Les seuils du corpus (Air.cs) ---
        static constexpr int kHotFrom = 27;      // à partir de cette température, il fait chaud
        static constexpr int kColdUpTo = 17;     // jusqu'à cette température, il fait froid
        static constexpr int kDryBelow = 30;     // en dessous de cette humidité, l'air est sec
        static constexpr int kHumidAbove = 70;   // au-dessus de cette humidité, l'air est humide

        // Les réglages de la retenue, modifiables pour un essai.
        struct Settings
        {
            int confirmReadings = 6;               // mesures de suite avant de croire à la situation (1 minute)
            int minGapSeconds = 30 * 60;           // écart minimal entre deux alertes
            int sameSituationGapSeconds = 2 * 3600;   // écart minimal pour répéter la même
            int quietAfterBootSeconds = 5 * 60;    // silence après le démarrage
        };

        AirAlertPolicy() = default;
        explicit AirAlertPolicy(const Settings& settings) : settings_(settings) {}

        // La situation d'une mesure. Fonction pure, traduction de AirConseilIntent.Classify.
        static AirSituation Classify(int temperature, int humidity, AirLevel air);

        // Prend en compte une nouvelle mesure. Renvoie true s'il faut donner l'alerte
        // MAINTENANT ; la situation est alors dans LastAlert().
        //   nowSeconds : secondes écoulées depuis le démarrage de la carte.
        bool Update(int temperature, int humidity, AirLevel air, int64_t nowSeconds);

        // La situation de la dernière alerte donnée (Fine s'il n'y en a jamais eu).
        AirSituation LastAlert() const { return lastAlert_; }

    private:
        Settings settings_;
        AirSituation current_ = AirSituation::Fine;   // la situation des dernières mesures
        int streak_ = 0;                              // nombre de mesures de suite dans cette situation
        AirSituation lastAlert_ = AirSituation::Fine;
        int64_t lastAlertAt_ = -1;                    // -1 : aucune alerte encore
    };

} // namespace companion::sensors
