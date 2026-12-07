// ============================================================================
// QuantizedOps.h — Opérations sur des nombres quantifiés en int8
// ============================================================================
// Traduction de LlmLab.Inference/QuantizedOps.cs (lui-même traduit de runq.c).
//
// Un tableau quantifié = des entiers de -127 à 127 (int8_t, le "sbyte" du C#)
// + un facteur d'échelle (float) par groupe d'entiers :
//     vraie valeur ≈ entier × échelle de son groupe
//
// Ici les fonctions prennent des pointeurs bruts : ce sont les boucles les
// plus chaudes du moteur, appelées des dizaines de fois par token.
// ============================================================================

#pragma once

#include <cstdint>

namespace companion::llm::QuantizedOps {

    // output[i] = values[i] × scales[i / groupSize], pour i de 0 à count - 1.
    void Dequantize(float* output, const int8_t* values, const float* scales, int count, int groupSize);

    // Quantifie les "count" float de x : écrit les entiers dans values et une échelle par groupe dans scales.
    void Quantize(int8_t* values, float* scales, const float* x, int count, int groupSize);

    // output (d) = w (d lignes × n colonnes) × x (n), tout étant quantifié.
    // n doit être un multiple de groupSize (vérifié au chargement du modèle).
    // Choisit seule la version vectorielle quand les conditions sont réunies, sinon la version de référence,
    // et partage les lignes entre les deux cœurs si ParallelRunner est démarré.
    void MatMul(float* output,
                const int8_t* xValues, const float* xScales,
                const int8_t* wValues, const float* wScales,
                int n, int d, int groupSize);

    // La version de référence, en C++ pur : identique à runq.c. Sert de repli et de comparaison.
    void MatMulScalar(float* output,
                      const int8_t* xValues, const float* xScales,
                      const int8_t* wValues, const float* wScales,
                      int n, int d, int groupSize);

    // La version vectorielle (instructions PIE de l'ESP32-P4, 16 entiers à la fois).
    // Exige : groupSize multiple de 16, xValues et wValues à des adresses multiples de 16,
    // n multiple de 16. Mêmes résultats que MatMulScalar, au bit près.
    void MatMulPie(float* output,
                   const int8_t* xValues, const float* xScales,
                   const int8_t* wValues, const float* wScales,
                   int n, int d, int groupSize);

    // true si MatMulPie peut être utilisée avec ces arguments.
    bool CanUsePie(const int8_t* xValues, const int8_t* wValues, int n, int groupSize);

} // namespace companion::llm::QuantizedOps
