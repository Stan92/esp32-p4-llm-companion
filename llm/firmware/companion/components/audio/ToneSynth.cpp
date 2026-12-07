// ============================================================================
// ToneSynth.cpp — Fabriquer le signal d'une mélodie
// ============================================================================
#include "ToneSynth.h"

#include <algorithm>   // std::min
#include <cmath>       // sinf

namespace companion::audio {

    namespace {
        constexpr float kTwoPi = 6.2831853f;

        // Le nombre d'échantillons d'une durée en millisecondes.
        size_t SamplesFor(int milliseconds)
        {
            return static_cast<size_t>(milliseconds) * ToneSynth::kSampleRate / 1000;
        }
    }

    size_t ToneSynth::SampleCount(std::span<const Note> notes)
    {
        size_t total = 0;
        for (const Note& note : notes)
        {
            total += SamplesFor(note.milliseconds);
        }

        return total;
    }

    size_t ToneSynth::Render(std::span<const Note> notes, float amplitude, std::span<int16_t> output)
    {
        const size_t fade = SamplesFor(kFadeMilliseconds);
        size_t written = 0;

        for (const Note& note : notes)
        {
            const size_t count = std::min(SamplesFor(note.milliseconds), output.size() - written);

            // De combien la sinusoïde avance entre deux échantillons : un tour complet
            // (2 pi) fois la fréquence, réparti sur les 22 050 échantillons d'une seconde.
            const float step = kTwoPi * note.frequencyHz / kSampleRate;

            for (size_t i = 0; i < count; i++)
            {
                // L'enveloppe : le volume monte de 0 à 1 au début de la note, et redescend
                // à 0 à la fin. Au milieu, elle vaut 1.
                float envelope = 1.0f;
                if (i < fade)
                {
                    envelope = static_cast<float>(i) / fade;
                }
                else if (count - i <= fade)
                {
                    envelope = static_cast<float>(count - i) / fade;
                }

                // Un silence (fréquence 0) donne sin(0) = 0 : rien à traiter à part.
                const float sample = sinf(step * i) * envelope * amplitude;
                output[written + i] = static_cast<int16_t>(sample * 32767.0f);
            }

            written += count;
        }

        return written;
    }

} // namespace companion::audio
