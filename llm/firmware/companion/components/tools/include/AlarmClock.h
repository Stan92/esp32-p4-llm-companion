// ============================================================================
// AlarmClock.h — Le réveil : quand sonner, quand se taire
// ============================================================================
// Un réveil unique : une heure, les jours de la semaine où il sonne, et un
// interrupteur. Cette classe ne fait que DÉCIDER : on lui donne l'heure une fois
// par seconde, elle répond « sonne maintenant », « arrête-toi » ou « rien ».
// Jouer la mélodie et dessiner l'écran sont l'affaire du programme principal.
//
// Classe sans matériel : elle ne lit aucune horloge. L'heure lui est donnée en
// « secondes locales » = les secondes écoulées depuis le 1er janvier 1970 en
// heure universelle, PLUS le décalage du lieu. Diviser ce nombre par 86 400
// donne le numéro du jour ; le reste donne l'heure dans la journée. On peut
// ainsi l'essayer sur PC en lui rejouant des heures inventées.
//
// Règles :
//   - le réveil sonne quand l'heure réglée vient d'être franchie, un jour coché ;
//   - une heure franchie depuis plus d'une minute ne fait plus sonner : si la
//     carte démarre à 7 h 30, ou reçoit l'heure avec retard, le réveil de 7 h
//     est perdu et non joué en retard ;
//   - « Reporter » fait resonner dix minutes plus tard, autant de fois qu'on veut ;
//   - sans réponse, la sonnerie s'arrête seule après cinq minutes.
// ============================================================================
#pragma once

#include <cstdint>

namespace companion::tools {

    struct AlarmSettings
    {
        bool enabled = false;
        int hour = 7;      // 0 à 23
        int minute = 0;    // 0 à 59
        // Les jours cochés, un bit par jour : bit 0 = lundi … bit 6 = dimanche.
        // 0b0011111 = du lundi au vendredi.
        uint8_t days = 0b0011111;
    };

    enum class AlarmEvent
    {
        None,      // rien de nouveau
        Ring,      // la sonnerie commence (ou reprend après un report)
        Timeout,   // personne n'a répondu : la sonnerie vient de s'arrêter seule
    };

    class AlarmClock
    {
    public:
        static constexpr int kSnoozeSeconds = 10 * 60;    // la durée d'un report
        static constexpr int kRingSeconds = 5 * 60;       // la sonnerie s'arrête seule après
        static constexpr int kLateSeconds = 60;           // au-delà, une heure franchie est perdue

        // Change le réglage. Une sonnerie ou un report en cours sont abandonnés.
        // L'heure et la minute sont ramenées dans leurs bornes.
        void Set(const AlarmSettings& settings);
        const AlarmSettings& Settings() const { return settings_; }

        // À appeler une fois par seconde environ, avec l'heure locale (voir en tête).
        AlarmEvent Update(int64_t localSeconds);

        bool Ringing() const { return ringing_; }

        // On a touché « Arrêter » : silence jusqu'à la prochaine heure réglée.
        void Stop();

        // On a touché « Reporter » : silence, puis nouvelle sonnerie dans dix minutes.
        void Snooze(int64_t localSeconds);

        // La prochaine sonnerie après "localSeconds" (un report en cours compte).
        // false : réveil coupé ou aucun jour coché.
        bool Next(int64_t localSeconds, int64_t& nextLocalSeconds) const;

        // Le jour de la semaine d'une heure locale : 0 = lundi … 6 = dimanche.
        static int Weekday(int64_t localSeconds);

    private:
        // L'instant de la sonnerie réglée pour le jour numéro "day" ; false si ce jour
        // n'est pas coché.
        bool InstantOn(int64_t day, int64_t& instant) const;

        AlarmSettings settings_;
        bool started_ = false;       // faux jusqu'au premier Update : pas d'heure précédente
        int64_t previous_ = 0;       // l'heure du dernier Update
        bool ringing_ = false;
        int64_t ringStart_ = 0;      // quand la sonnerie en cours a commencé
        int64_t snoozeUntil_ = 0;    // 0 = pas de report en attente
    };

} // namespace companion::tools
