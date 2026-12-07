// ============================================================================
// ToneSynth.h — Fabriquer le signal d'une mélodie
// ============================================================================
// Un haut-parleur ne reçoit pas des « notes » : il reçoit une suite de nombres,
// les ÉCHANTILLONS, qui disent à chaque instant où doit se trouver sa membrane.
// Ici, 22 050 nombres par seconde, chacun entre -32 768 et 32 767 (un short en C#).
//
// Un son pur est une sinusoïde : la membrane va et vient régulièrement. Le nombre
// d'allers-retours par seconde est la FRÉQUENCE, en hertz : 440 Hz donne le « la »
// du diapason ; le double (880 Hz) donne le même « la », une octave plus haut.
//
// Cette classe transforme une liste de notes (fréquence + durée) en échantillons.
// Calcul pur, sans matériel : mêmes notes, mêmes nombres.
// ============================================================================
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace companion::audio {

    // Une note : sa fréquence et sa durée. Une fréquence de 0 est un silence.
    struct Note
    {
        int frequencyHz;
        int milliseconds;
    };

    class ToneSynth
    {
    public:
        // Nombre d'échantillons par seconde. C'est le réglage par défaut du pilote de la carte.
        static constexpr int kSampleRate = 22050;

        // Durée de la montée et de la descente du volume au début et à la fin de chaque
        // note. Sans elles, le signal démarrerait et s'arrêterait net, et l'on entendrait
        // un « clac » à chaque note.
        static constexpr int kFadeMilliseconds = 8;

        // Le nombre d'échantillons que demandent ces notes.
        static size_t SampleCount(std::span<const Note> notes);

        // Écrit les échantillons des notes dans "output" et renvoie le nombre écrit
        // (au plus output.size()).
        //   amplitude : la force du signal, de 0.0 (silence) à 1.0 (le maximum).
        static size_t Render(std::span<const Note> notes, float amplitude, std::span<int16_t> output);
    };

} // namespace companion::audio
