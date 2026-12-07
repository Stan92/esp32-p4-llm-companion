// ============================================================================
// MathOps.cpp — Les briques mathématiques du transformer
// ============================================================================
// Le code est volontairement le même qu'en C#, dans le même ordre d'opérations :
// c'est ce qui permet d'obtenir les mêmes tokens que LlmLab à température 0.
// ============================================================================

#include "MathOps.h"

#include <cmath>     // sqrtf, expf, powf, cosf, sinf : versions "float" (suffixe f)
#include <cstddef>

namespace companion::llm::MathOps {

    // constexpr : constante connue à la compilation (≈ "const" en C#).
    static constexpr float kRmsNormEpsilon = 1e-5f;
    static constexpr float kRopeBase = 10000.0f;

    void RmsNorm(std::span<float> output, std::span<const float> x, std::span<const float> weight)
    {
        float sumOfSquares = 0.0f;
        for (size_t j = 0; j < x.size(); j++)
        {
            sumOfSquares += x[j] * x[j];
        }

        const float inverseRms = 1.0f / sqrtf(sumOfSquares / x.size() + kRmsNormEpsilon);

        for (size_t j = 0; j < x.size(); j++)
        {
            output[j] = weight[j] * (inverseRms * x[j]);
        }
    }

    void Softmax(std::span<float> x)
    {
        if (x.empty())
        {
            return;
        }

        // Soustraire le maximum avant l'exponentielle évite un dépassement (exp(1000) = infini).
        float max = x[0];
        for (size_t i = 1; i < x.size(); i++)
        {
            if (x[i] > max)
            {
                max = x[i];
            }
        }

        float sum = 0.0f;
        for (size_t i = 0; i < x.size(); i++)
        {
            x[i] = expf(x[i] - max);
            sum += x[i];
        }

        for (size_t i = 0; i < x.size(); i++)
        {
            x[i] /= sum;
        }
    }

    void MatMul(std::span<float> output, std::span<const float> x, std::span<const float> w, int n, int d)
    {
        // Pointeurs bruts dans la boucle la plus chaude du programme : .data() donne
        // l'adresse du premier élément. On perd le contrôle des bornes de std::span,
        // on gagne la certitude que le compilateur n'ajoute rien dans la boucle.
        const float* xData = x.data();
        const float* wData = w.data();

        for (int i = 0; i < d; i++)
        {
            // La ligne i de la matrice commence à l'indice i * n (stockage à plat).
            const float* row = wData + static_cast<size_t>(i) * n;

            float value = 0.0f;
            for (int j = 0; j < n; j++)
            {
                value += row[j] * xData[j];
            }

            output[i] = value;
        }
    }

    float Silu(float x)
    {
        const float sigmoid = 1.0f / (1.0f + expf(-x));
        return x * sigmoid;
    }

    void SwiGlu(std::span<float> hidden, std::span<const float> gate)
    {
        for (size_t i = 0; i < hidden.size(); i++)
        {
            hidden[i] = Silu(hidden[i]) * gate[i];
        }
    }

    void Rope(std::span<float> vector, int position, int headSize)
    {
        for (size_t i = 0; i + 1 < vector.size(); i += 2)
        {
            const int indexInHead = static_cast<int>(i) % headSize;

            // Chaque paire tourne à sa propre vitesse : rapide pour les premières, lente pour les dernières.
            const float frequency = 1.0f / powf(kRopeBase, indexInHead / static_cast<float>(headSize));

            const float angle = position * frequency;
            const float cosine = cosf(angle);
            const float sine = sinf(angle);

            const float v0 = vector[i];
            const float v1 = vector[i + 1];
            vector[i] = v0 * cosine - v1 * sine;
            vector[i + 1] = v0 * sine + v1 * cosine;
        }
    }

    void RopeAngles(std::span<float> cosines, std::span<float> sines, int position, int headSize)
    {
        // Une valeur par paire d'une tête : indices 0, 2, 4… dans la tête.
        for (int pair = 0; pair < headSize / 2; pair++)
        {
            const int indexInHead = pair * 2;
            const float frequency = 1.0f / powf(kRopeBase, indexInHead / static_cast<float>(headSize));
            const float angle = position * frequency;
            cosines[pair] = cosf(angle);
            sines[pair] = sinf(angle);
        }
    }

    void RopeRotate(std::span<float> vector, std::span<const float> cosines, std::span<const float> sines, int headSize)
    {
        for (size_t i = 0; i + 1 < vector.size(); i += 2)
        {
            // Rang de la paire dans sa tête : c'est lui qui désigne l'angle déjà calculé.
            const size_t pair = (i % headSize) / 2;
            const float cosine = cosines[pair];
            const float sine = sines[pair];

            const float v0 = vector[i];
            const float v1 = vector[i + 1];
            vector[i] = v0 * cosine - v1 * sine;
            vector[i + 1] = v0 * sine + v1 * cosine;
        }
    }

} // namespace companion::llm::MathOps
