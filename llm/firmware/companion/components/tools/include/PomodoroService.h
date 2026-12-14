// ============================================================================
// PomodoroService.h — Le Pomodoro de la carte
// ============================================================================
// La méthode Pomodoro : on travaille sans interruption pendant une durée fixe
// (25 minutes en général), puis on fait une courte pause ; tous les quatre
// Pomodoros, la pause est plus longue.
//
// Ceci est un SERVICE : il garde l'état (un Pomodoro tourne-t-il ? combien sont
// terminés ?) et sait compter le temps. Les OUTILS de l'agent (RealTools.h) ne
// sont que de fines enveloppes autour de lui.
//
// Comparaison C# : une classe de service injectée dans des contrôleurs. Les
// contrôleurs (les outils) traduisent une demande en appel de méthode ; la
// logique est ici.
//
// Le service ne crée aucune tâche et ne se réveille pas tout seul : il faut
// appeler Poll() régulièrement (une fois par seconde suffit) pour savoir si le
// Pomodoro vient de se terminer.
//
// PAS protégé contre les accès simultanés : une seule tâche doit s'en servir
// (ici, la tâche du LLM).
// ============================================================================
#pragma once

#include <cstdint>

namespace companion::tools {

    class PomodoroService
    {
    public:
        // Ce que rend l'arrêt d'un Pomodoro.
        struct StopResult
        {
            bool finished;       // true : il était allé au bout ; false : interrompu (ou aucun en cours)
            int completed;       // Pomodoros terminés depuis le démarrage de la carte
            int pauseMinutes;    // pause proposée (seulement si finished)
        };

        // secondsPerMinute : durée d'une « minute » en secondes. 60 en temps normal ; une petite
        // valeur (1 ou 2) permet d'essayer un Pomodoro de 25 minutes en 25 secondes.
        // "explicit" : interdit qu'un simple entier soit converti en service sans qu'on l'écrive.
        explicit PomodoroService(int secondsPerMinute = 60);

        // Lance un Pomodoro (remplace celui en cours). Les minutes sont ramenées entre 15 et 60,
        // les durées que le modèle a vues à l'entraînement.
        // Renvoie le nombre de Pomodoros DÉJÀ terminés.
        int Start(int minutes);

        // Arrête le Pomodoro. S'il était allé au bout, il est compté et une pause est proposée
        // (15 minutes tous les 4 Pomodoros, 5 sinon).
        StopResult Stop();

        // true tant qu'un Pomodoro compte encore son temps.
        bool Running() const { return state_ == State::Running; }

        // Secondes restantes, arrondies au-dessus ; 0 si aucun Pomodoro ne tourne.
        int RemainingSeconds() const;

        // Pomodoros allés au bout depuis le démarrage de la carte.
        int Completed() const { return completed_; }

        // Remet le compteur à une valeur connue : celle d'avant un redémarrage (retenue par
        // l'appelant), ou zéro quand la journée change. Ne touche pas au Pomodoro en cours.
        void Restore(int completed) { completed_ = completed > 0 ? completed : 0; }

        // À appeler régulièrement. Rend true UNE seule fois, quand le Pomodoro arrive au bout.
        bool Poll();

    private:
        enum class State
        {
            Idle,       // aucun Pomodoro
            Running,    // le temps tourne
            Finished,   // arrivé au bout, pas encore arrêté (Stop le comptera)
        };

        int secondsPerMinute_;
        State state_ = State::Idle;
        int64_t endMicros_ = 0;   // instant de fin, en microsecondes depuis le démarrage
        int completed_ = 0;
    };

} // namespace companion::tools
