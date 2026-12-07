// ============================================================================
// Profiler.h — Où passe le temps d'un appel au modèle ?
// ============================================================================
// Avant d'optimiser, on mesure : sans chiffres, on accélère ce qui ne compte pas.
// Ce petit outil additionne le temps passé dans chaque partie du forward pass.
// Coût : deux lectures d'horloge par section, soit quelques dizaines de
// microsecondes par token, négligeable devant les dizaines de millisecondes
// d'un token.
// ============================================================================

#pragma once

#include <cstdint>

#include "esp_timer.h"

namespace companion::llm {

    // Les parties mesurées. "Count" en dernier donne le nombre de sections.
    enum class Section
    {
        MatMul,      // multiplications de matrices
        Quantize,    // conversion des entrées en int8
        Attention,   // scores Q·K, softmax, moyenne pondérée des V
        Other,       // normalisations, RoPE, SwiGLU, additions
        Count,
    };

    class Profiler
    {
    public:
        // Temps cumulé par section, en microsecondes. "static" : partagé par tout le programme.
        static int64_t micros[static_cast<int>(Section::Count)];

        static void Reset()
        {
            for (int64_t& value : micros)
            {
                value = 0;
            }
        }

        static const char* Name(Section section)
        {
            switch (section)
            {
                case Section::MatMul: return "MatMul";
                case Section::Quantize: return "Quantize";
                case Section::Attention: return "Attention";
                default: return "Autre";
            }
        }
    };

    // Chronomètre de portée (RAII) : démarre à sa création, ajoute le temps écoulé
    // à sa section quand il est détruit, c'est-à-dire à l'accolade fermante.
    //     { ScopedTimer timer(Section::MatMul);  ...calcul...  }
    // Comparaison C# : un objet IDisposable utilisé avec "using".
    class ScopedTimer
    {
    public:
        explicit ScopedTimer(Section section) : section_(section), start_(esp_timer_get_time()) {}

        ~ScopedTimer()
        {
            Profiler::micros[static_cast<int>(section_)] += esp_timer_get_time() - start_;
        }

    private:
        Section section_;
        int64_t start_;
    };

} // namespace companion::llm
