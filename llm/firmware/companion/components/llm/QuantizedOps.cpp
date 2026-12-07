// ============================================================================
// QuantizedOps.cpp — Quantifier, déquantifier, multiplier
// ============================================================================

#include "QuantizedOps.h"

#include <cmath>     // fabsf, roundf
#include <cstddef>
#include <cstring>

#include "ParallelRunner.h"
#include "soc/soc_caps.h"   // SOC_CPU_HAS_PIE : ce processeur a-t-il les instructions vectorielles ?

// La fonction écrite en assembleur dans GroupDotsPie.S. extern "C" : son nom n'est pas
// transformé par le compilateur C++, il est exactement celui écrit dans le fichier .S.
extern "C" void companion_llm_group_dots_s8(const int8_t* x, const int8_t* w, int32_t* sums,
                                            int groups, int vectorsPerGroup);

namespace companion::llm::QuantizedOps {

    static constexpr float kMaxQuantized = 127.0f;

    // Nombre maximal de groupes dans une ligne pour la version vectorielle (taille d'un tableau sur la pile).
    static constexpr int kMaxGroupsPerRow = 64;

    // Taille minimale d'une multiplication (lignes × colonnes) pour la partager entre deux cœurs.
    static constexpr long kMinProductsForTwoCores = 4096;

    void Dequantize(float* output, const int8_t* values, const float* scales, int count, int groupSize)
    {
        for (int i = 0; i < count; i++)
        {
            output[i] = values[i] * scales[i / groupSize];
        }
    }

    void Quantize(int8_t* values, float* scales, const float* x, int count, int groupSize)
    {
        const int groupCount = count / groupSize;
        for (int group = 0; group < groupCount; group++)
        {
            const float* in = x + group * groupSize;
            int8_t* out = values + group * groupSize;

            // 1. La plus grande valeur absolue du groupe fixe son échelle.
            float max = 0.0f;
            for (int i = 0; i < groupSize; i++)
            {
                const float magnitude = fabsf(in[i]);
                if (magnitude > max)
                {
                    max = magnitude;
                }
            }

            const float scale = max / kMaxQuantized;
            scales[group] = scale;

            // Groupe entièrement nul : éviter 0 / 0 (même garde-fou qu'en C#).
            if (scale == 0.0f)
            {
                std::memset(out, 0, groupSize);
                continue;
            }

            // 2. Chaque valeur devient l'entier le plus proche de valeur / échelle.
            //    roundf arrondit 2,5 à 3 et -2,5 à -3 (comme MidpointRounding.AwayFromZero).
            for (int i = 0; i < groupSize; i++)
            {
                out[i] = static_cast<int8_t>(roundf(in[i] / scale));
            }
        }
    }

    void MatMulScalar(float* output,
                      const int8_t* xValues, const float* xScales,
                      const int8_t* wValues, const float* wScales,
                      int n, int d, int groupSize)
    {
        // Les échelles du poids se suivent dans le même ordre que les groupes : on avance
        // un pointeur au lieu de recalculer un indice par division à chaque groupe.
        const float* wScale = wScales;

        for (int i = 0; i < d; i++)
        {
            const int8_t* row = wValues + static_cast<size_t>(i) * n;
            const float* xScale = xScales;
            float value = 0.0f;

            for (int j = 0; j < n; j += groupSize)
            {
                // Somme de produits d'ENTIERS : exacte, sans arrondi, et peu coûteuse.
                int32_t sum = 0;
                for (int k = 0; k < groupSize; k++)
                {
                    sum += static_cast<int32_t>(xValues[j + k]) * static_cast<int32_t>(row[j + k]);
                }

                // Remise à l'échelle, une fois par groupe.
                value += static_cast<float>(sum) * (*wScale++) * (*xScale++);
            }

            output[i] = value;
        }
    }

    bool CanUsePie(const int8_t* xValues, const int8_t* wValues, int n, int groupSize)
    {
#if SOC_CPU_HAS_PIE
        // uintptr_t : un entier de la taille d'une adresse, pour pouvoir tester ses bits.
        // « & 15 » garde les 4 derniers bits : ils valent 0 pour un multiple de 16.
        const bool aligned = ((reinterpret_cast<uintptr_t>(xValues) | reinterpret_cast<uintptr_t>(wValues)) & 15) == 0;
        return aligned && groupSize % 16 == 0 && n % 16 == 0 && n / groupSize <= kMaxGroupsPerRow;
#else
        return false;
#endif
    }

    void MatMulPie(float* output,
                   const int8_t* xValues, const float* xScales,
                   const int8_t* wValues, const float* wScales,
                   int n, int d, int groupSize)
    {
#if SOC_CPU_HAS_PIE
        const int groups = n / groupSize;
        const int vectorsPerGroup = groupSize / 16;
        const float* wScale = wScales;

        // Petit tableau sur la pile : une somme entière par groupe de la ligne.
        int32_t sums[kMaxGroupsPerRow];

        for (int i = 0; i < d; i++)
        {
            // 1. L'assembleur calcule les sommes de produits d'entiers de toute la ligne.
            companion_llm_group_dots_s8(xValues, wValues + static_cast<size_t>(i) * n, sums, groups, vectorsPerGroup);

            // 2. Remise à l'échelle en float, dans le même ordre que la version de référence.
            float value = 0.0f;
            for (int g = 0; g < groups; g++)
            {
                value += static_cast<float>(sums[g]) * (*wScale++) * xScales[g];
            }

            output[i] = value;
        }
#else
        MatMulScalar(output, xValues, xScales, wValues, wScales, n, d, groupSize);
#endif
    }

    namespace {

        // Tout ce qu'il faut pour calculer une moitié de MatMul : c'est le « contexte »
        // passé aux deux cœurs par ParallelRunner.
        struct MatMulJob
        {
            float* output;
            const int8_t* xValues;
            const float* xScales;
            const int8_t* wValues;
            const float* wScales;
            int n;
            int d;
            int groupSize;
            bool usePie;
        };

        // Calcule les lignes [begin, end) : il suffit de décaler la sortie, la matrice et ses échelles.
        void MatMulRows(const MatMulJob& job, int begin, int end)
        {
            const int groups = job.n / job.groupSize;
            float* output = job.output + begin;
            const int8_t* wValues = job.wValues + static_cast<size_t>(begin) * job.n;
            const float* wScales = job.wScales + static_cast<size_t>(begin) * groups;

            if (job.usePie)
            {
                MatMulPie(output, job.xValues, job.xScales, wValues, wScales, job.n, end - begin, job.groupSize);
            }
            else
            {
                MatMulScalar(output, job.xValues, job.xScales, wValues, wScales, job.n, end - begin, job.groupSize);
            }
        }

        // La part 0 fait la première moitié des lignes, la part 1 la seconde.
        void MatMulHalf(void* context, int part)
        {
            const MatMulJob& job = *static_cast<const MatMulJob*>(context);
            const int middle = job.d / 2;
            MatMulRows(job, part == 0 ? 0 : middle, part == 0 ? middle : job.d);
        }

    } // namespace

    void MatMul(float* output,
                const int8_t* xValues, const float* xScales,
                const int8_t* wValues, const float* wScales,
                int n, int d, int groupSize)
    {
        MatMulJob job{output, xValues, xScales, wValues, wScales, n, d, groupSize,
                      CanUsePie(xValues, wValues, n, groupSize)};

        // Deux cœurs : chaque ligne de sortie est indépendante des autres, on peut donc
        // en confier la moitié à l'autre cœur sans rien changer au résultat.
        // Seuil : en dessous de quelques milliers de produits, réveiller l'autre cœur
        // coûterait plus que le calcul lui-même.
        ParallelRunner& runner = ParallelRunner::Instance();
        if (runner.IsEnabled() && d >= 2 && static_cast<long>(n) * d >= kMinProductsForTwoCores)
        {
            runner.Run(MatMulHalf, &job);
        }
        else
        {
            MatMulRows(job, 0, d);
        }
    }

} // namespace companion::llm::QuantizedOps
