// ============================================================================
// MotionSensor.h — Le détecteur de mouvement infrarouge (type AM312)
// ============================================================================
// Un détecteur « PIR » (infrarouge passif) réagit à la chaleur d'un corps qui se
// déplace devant lui. Il n'a qu'un fil de signal : sa sortie passe à l'état haut
// (3,3 volts) quand il voit un mouvement, y reste environ deux secondes, puis
// retombe à l'état bas. Il ne dit ni où ni combien : seulement « ça a bougé ».
//
// Deux pièges, traités ici :
//   - l'impulsion est courte. Un programme qui ne regarde la broche qu'une fois
//     par seconde, ou qui est occupé ailleurs pendant un calcul, peut la manquer.
//     On demande donc au processeur de nous PRÉVENIR à chaque montée du signal
//     (une « interruption », l'équivalent matériel d'un événement C#) : la fonction
//     appelée se contente de lever un drapeau, lu plus tard par Poll() ;
//   - sans détecteur branché, une broche d'entrée « flotte » et lit n'importe quoi.
//     On active la résistance de rappel interne vers la masse : broche libre = état
//     bas = « aucun mouvement ». La carte se comporte alors comme s'il n'y avait pas
//     de détecteur, sans rien avoir à régler.
//
// À la mise sous tension, le détecteur met jusqu'à une minute à se stabiliser et
// peut se déclencher seul pendant ce temps : c'est à l'appelant d'ignorer ses
// premières réponses s'il en tire une action.
// ============================================================================
#pragma once

#include <atomic>

namespace companion::sensors {

    class MotionSensor
    {
    public:
        // Prépare la broche (numéro de GPIO) en entrée et s'abonne à ses montées.
        // Rend false si la broche n'a pas pu être configurée.
        bool Init(int gpio);

        // true si un mouvement a été vu depuis l'appel précédent. Le drapeau est
        // remis à zéro par la lecture : chaque mouvement n'est donc rendu qu'une fois.
        bool Poll();

        // L'état de la sortie du détecteur à cet instant : true = état haut.
        bool Level() const;

    private:
        // Appelée par le processeur à chaque montée du signal. Elle interrompt le
        // programme en cours : elle doit être très courte et ne rien appeler de lent.
        static void OnRisingEdge(void* self);

        int gpio_ = -1;
        // std::atomic : écrit par l'interruption, lu par une tâche, sans verrou.
        std::atomic<bool> seen_{false};
    };

} // namespace companion::sensors
