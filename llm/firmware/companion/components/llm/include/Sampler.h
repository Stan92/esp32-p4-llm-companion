// ============================================================================
// Sampler.h — Choisir le token suivant à partir des logits
// ============================================================================
// Traduction de LlmLab.Inference/XorShiftRandom.cs et Sampler.cs, où chaque
// réglage (température, top-p) est expliqué.
// ============================================================================

#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace companion::llm {

    // Générateur pseudo-aléatoire xorshift* : le même que run.c et que le C#.
    // Même graine = même suite de nombres, sur le PC comme sur la carte.
    class XorShiftRandom
    {
    public:
        // "explicit" : interdit la conversion implicite d'un entier en XorShiftRandom.
        // Une graine nulle bloquerait le générateur à zéro : elle est remplacée par 1.
        explicit XorShiftRandom(uint64_t seed) : state_(seed != 0 ? seed : 1) {}

        uint32_t NextUInt32();

        // Nombre entre 0 inclus et 1 exclu.
        float NextSingle();

    private:
        uint64_t state_;
    };

    // Un candidat du top-p : une probabilité et le token correspondant.
    struct TokenProbability
    {
        float probability;
        int index;
    };

    class Sampler
    {
    public:
        //   temperature : 0 = toujours le token le plus probable ; plus haut = plus de variété
        //   topP        : garde les tokens les plus probables jusqu'à ce cumul (0 ou 1 = désactivé)
        Sampler(int vocabSize, float temperature, float topP, uint64_t seed);

        // Choisit un token. ATTENTION : modifie les logits en place (ils deviennent des probabilités).
        int Sample(std::span<float> logits);

        // Indice de la plus grande valeur (le premier en cas d'égalité).
        static int ArgMax(std::span<const float> values);

    private:
        static int SampleFromDistribution(std::span<const float> probabilities, float coin);
        int SampleTopP(std::span<const float> probabilities, float coin);

        float temperature_;
        float topP_;
        XorShiftRandom random_;
        std::vector<TokenProbability> candidates_;   // tampon réutilisé à chaque tirage
    };

} // namespace companion::llm
