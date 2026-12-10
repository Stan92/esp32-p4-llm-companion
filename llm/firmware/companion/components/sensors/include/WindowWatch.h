// ============================================================================
// WindowWatch.h — La fenêtre est-elle restée ouverte ?
// ============================================================================
// La carte n'a pas de capteur sur la fenêtre. Mais quand on ouvre, l'air du
// dehors entre et la température de la pièce chute bien plus vite qu'elle ne
// le fait jamais toute seule : c'est cette chute que l'on guette.
//
// Les règles viennent des mesures relevées dans une pièce pendant une journée :
//   - fenêtres fermées, la température bouge de 0,1 degré en dix minutes, et
//     de moins de 0,4 degré neuf fois sur dix ;
//   - fenêtre ouverte, elle perd de 1,5 à 5 degrés en un quart d'heure.
//
//   OUVERTE  : la température a perdu au moins 1 degré en 15 minutes.
//   REFERMÉE : elle a regagné 70 % de ce qu'elle avait perdu (et au moins
//              0,5 degré), sans redescendre plus bas depuis trois minutes. Une
//              remontée partielle ne suffit pas. Mesuré fenêtre ouverte vingt
//              minutes : 4 degrés perdus en cinq minutes, puis la pièce en
//              regagne 2 TOUTE SEULE et s'y tient (l'air froid se mélange) ;
//              c'est seulement une fois refermée qu'elle revient, en cinq
//              minutes, à sa température de départ.
//   RAPPEL   : toujours ouverte un quart d'heure après, puis une demi-heure
//              après. Ensuite la carte se tait : on a compris.
//
// Limites, à connaître : une fenêtre entrouverte, ou ouverte par temps doux,
// refroidit trop lentement pour être vue. Et toute chute rapide est prise pour
// une fenêtre (une porte ouverte sur une pièce froide, la carte déplacée).
//
// La température est d'abord moyennée minute par minute : le capteur donne une
// mesure toutes les dix secondes, et une moyenne de six mesures gomme leur
// bruit. Les comparaisons se font entre ces moyennes.
//
// Classe sans matériel et sans horloge : on lui donne les mesures et l'heure.
// Comparaison C# : une petite machine à états, alimentée par un flux de mesures.
// ============================================================================
#pragma once

#include <array>
#include <cstdint>

namespace companion::sensors {

    // Ce qu'une mesure vient de déclencher.
    enum class WindowEvent
    {
        None,       // rien de nouveau
        Opened,     // la fenêtre vient d'être vue ouverte
        Reminder,   // elle est toujours ouverte : il est temps de le rappeler
        Closed,     // elle vient d'être vue refermée (ou on a cessé de la suivre)
    };

    class WindowWatch
    {
    public:
        // Les réglages, modifiables pour un essai.
        struct Settings
        {
            float openDrop = 1.0f;       // baisse, en degrés, qui signale l'ouverture…
            int openMinutes = 15;        // …quand elle se produit en moins de ce temps
            float closeRise = 0.5f;      // remontée minimale, en degrés, pour croire à la fermeture…
            float closeShare = 0.7f;     // …et part de la baisse qu'il faut avoir regagnée…
            int closeQuietMinutes = 3;   // …sans nouveau point bas depuis ce nombre de minutes
            int reminderMinutes = 15;    // un rappel tous les…
            int reminders = 2;           // …et pas plus de rappels que cela
            int forgetMinutes = 120;     // sans fermeture vue après ce délai, on cesse de suivre
        };

        WindowWatch() = default;
        explicit WindowWatch(const Settings& settings) : settings_(settings) {}

        // Prend en compte une mesure et dit ce qu'elle déclenche. Les décisions sont
        // prises une fois par minute, quand la moyenne de la minute écoulée est connue.
        //   seconds : une horloge qui avance sans jamais reculer (le temps écoulé depuis
        //             le démarrage convient) ;
        //   celsius : la température de la pièce.
        WindowEvent Add(int64_t seconds, float celsius);

        // La fenêtre est-elle vue ouverte en ce moment ?
        bool IsOpen() const { return open_; }

        // Depuis combien de minutes elle est vue ouverte (0 si elle ne l'est pas).
        int OpenMinutes() const { return open_ ? static_cast<int>(lastMinute_ - openedMinute_) : 0; }

    private:
        // Les moyennes des dernières minutes, de la plus ancienne à la plus récente. Il en
        // faut une de plus que la plus longue des deux durées de comparaison.
        static constexpr int kKept = 16;

        Settings settings_;
        std::array<float, kKept> minutes_ = {};
        int count_ = 0;

        // La minute en cours : somme et nombre de mesures, pour en faire la moyenne.
        int64_t minuteIndex_ = -1;   // numéro de la minute en cours (secondes / 60)
        double sum_ = 0.0;
        int samples_ = 0;

        bool open_ = false;
        int64_t openedMinute_ = 0;   // la minute où l'ouverture a été vue
        int64_t lastMinute_ = 0;     // la dernière minute examinée
        int remindersDone_ = 0;
        float before_ = 0.0f;        // la température juste avant l'ouverture
        float lowest_ = 0.0f;        // la plus basse atteinte depuis
        int64_t lowestMinute_ = 0;   // la minute où elle a été atteinte

        void Push(float value);
        void Restart();   // ne garde que la dernière moyenne
        WindowEvent Evaluate(int64_t minute);
    };

} // namespace companion::sensors
