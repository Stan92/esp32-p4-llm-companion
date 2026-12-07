// ============================================================================
// MathOps.h — Les briques mathématiques du transformer
// ============================================================================
// Traduction de LlmLab.Inference/MathOps.cs, fonction pour fonction.
//
// std::span<float> est l'équivalent exact de Span<float> en C# : une « vue »
// sur des float qui appartiennent à quelqu'un d'autre (une adresse + une
// longueur), sans copie. std::span<const float> = ReadOnlySpan<float>.
//
// Ce sont des fonctions libres dans un namespace : c'est l'usage en C++ là où
// le C# écrirait une "static class".
//
// Pas de contrôle des tailles ici (le C# levait ArgumentException) : ces
// fonctions sont appelées des milliers de fois par token et uniquement par
// Transformer, qui garantit les tailles. C'est aussi le choix de run.c.
// ============================================================================

#pragma once

#include <span>

namespace companion::llm::MathOps {

    // Normalisation RMS : output = weight * x / rms(x).
    void RmsNorm(std::span<float> output, std::span<const float> x, std::span<const float> weight);

    // Scores → probabilités (somme = 1), en place.
    void Softmax(std::span<float> x);

    // Produit matrice × vecteur : output (d) = w (d lignes × n colonnes, à plat) × x (n).
    void MatMul(std::span<float> output, std::span<const float> x, std::span<const float> w, int n, int d);

    // SiLU : x * sigmoïde(x).
    float Silu(float x);

    // hidden = silu(hidden) * gate, en place.
    void SwiGlu(std::span<float> hidden, std::span<const float> gate);

    // RoPE : fait tourner les paires de nombres du vecteur selon la position.
    void Rope(std::span<float> vector, int position, int headSize);

    // RoPE en deux temps (optimisation de l'étape 6 du module 3).
    // Les angles ne dépendent que de la position et du rang de la paire dans sa tête : il n'y a
    // que headSize / 2 valeurs différentes. On les calcule UNE fois par token (RopeAngles),
    // puis on les réutilise pour Q et K de toutes les couches (RopeRotate), au lieu de refaire
    // powf, cosf et sinf pour chaque paire de chaque vecteur de chaque couche.
    // Mêmes formules que Rope : mêmes résultats, au bit près.
    void RopeAngles(std::span<float> cosines, std::span<float> sines, int position, int headSize);
    void RopeRotate(std::span<float> vector, std::span<const float> cosines, std::span<const float> sines, int headSize);

} // namespace companion::llm::MathOps
