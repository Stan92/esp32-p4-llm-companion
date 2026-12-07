// ============================================================================
// Sampler.cpp — Argmax, température et top-p
// ============================================================================

#include "Sampler.h"

#include <algorithm>   // std::sort

#include "MathOps.h"

namespace companion::llm {

    uint32_t XorShiftRandom::NextUInt32()
    {
        // Trois « brassages » de bits, puis une multiplication : identique à run.c.
        state_ ^= state_ >> 12;
        state_ ^= state_ << 25;
        state_ ^= state_ >> 27;
        return static_cast<uint32_t>((state_ * 0x2545F4914F6CDD1DULL) >> 32);
    }

    float XorShiftRandom::NextSingle()
    {
        // 24 bits de hasard divisés par 2^24 : un float dans [0, 1).
        return (NextUInt32() >> 8) / 16777216.0f;
    }

    Sampler::Sampler(int vocabSize, float temperature, float topP, uint64_t seed)
        : temperature_(temperature), topP_(topP), random_(seed)
    {
        candidates_.reserve(vocabSize);
    }

    int Sampler::ArgMax(std::span<const float> values)
    {
        int best = 0;
        for (size_t i = 1; i < values.size(); i++)
        {
            if (values[i] > values[best])
            {
                best = static_cast<int>(i);
            }
        }

        return best;
    }

    int Sampler::Sample(std::span<float> logits)
    {
        if (temperature_ == 0.0f)
        {
            return ArgMax(logits);
        }

        // Diviser par la température : < 1 accentue les écarts, > 1 les aplatit.
        for (float& logit : logits)   // "float&" : on modifie l'élément lui-même, pas une copie
        {
            logit /= temperature_;
        }

        MathOps::Softmax(logits);
        const float coin = random_.NextSingle();

        if (topP_ <= 0.0f || topP_ >= 1.0f)
        {
            return SampleFromDistribution(logits, coin);
        }

        return SampleTopP(logits, coin);
    }

    int Sampler::SampleFromDistribution(std::span<const float> probabilities, float coin)
    {
        // On avance dans la liste en cumulant les probabilités ; on s'arrête quand
        // le cumul dépasse le nombre tiré.
        float cdf = 0.0f;
        for (size_t i = 0; i < probabilities.size(); i++)
        {
            cdf += probabilities[i];
            if (coin < cdf)
            {
                return static_cast<int>(i);
            }
        }

        return static_cast<int>(probabilities.size()) - 1;   // en cas d'arrondi
    }

    int Sampler::SampleTopP(std::span<const float> probabilities, float coin)
    {
        const int n = static_cast<int>(probabilities.size());

        // Écarter d'emblée les tokens trop improbables pour entrer dans le top-p.
        const float cutoff = (1.0f - topP_) / (n - 1);
        candidates_.clear();
        for (int i = 0; i < n; i++)
        {
            if (probabilities[i] >= cutoff)
            {
                candidates_.push_back({probabilities[i], i});
            }
        }

        if (candidates_.empty())
        {
            return SampleFromDistribution(probabilities, coin);
        }

        // Tri par probabilité décroissante ; à égalité, le plus petit indice d'abord.
        // Le troisième argument est une « lambda », comme en C# : (a, b) => ...
        std::sort(candidates_.begin(), candidates_.end(),
                  [](const TokenProbability& a, const TokenProbability& b)
                  {
                      if (a.probability != b.probability)
                      {
                          return a.probability > b.probability;
                      }
                      return a.index < b.index;
                  });

        // Garder les premiers jusqu'à dépasser topP.
        const int count = static_cast<int>(candidates_.size());
        float cumulative = 0.0f;
        int lastIndex = count - 1;
        for (int i = 0; i < count; i++)
        {
            cumulative += candidates_[i].probability;
            if (cumulative > topP_)
            {
                lastIndex = i;
                break;
            }
        }

        // Tirer parmi les tokens gardés.
        const float r = coin * cumulative;
        float cdf = 0.0f;
        for (int i = 0; i <= lastIndex; i++)
        {
            cdf += candidates_[i].probability;
            if (r < cdf)
            {
                return candidates_[i].index;
            }
        }

        return candidates_[lastIndex].index;
    }

} // namespace companion::llm
