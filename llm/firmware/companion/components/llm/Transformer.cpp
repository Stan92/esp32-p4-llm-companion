// ============================================================================
// Transformer.cpp — Le forward pass
// ============================================================================
// Même code que Transformer.Forward en C#, ligne pour ligne. Les commentaires
// de fond (pourquoi Q, K, V ; pourquoi la connexion résiduelle…) sont dans le
// C# (LlmLab.Inference/Transformer.cs) ; ici on commente ce qui change.
// ============================================================================

#include "Transformer.h"

#include <cmath>

#include "MathOps.h"
#include "esp_heap_caps.h"

namespace companion::llm {

    bool Transformer::Init(const ModelConfig& config, const float* weights, uint32_t bufferCaps)
    {
        config_ = config;
        weights_ = TransformerWeights(config, weights);
        cachedPositions_ = 0;

        const size_t dim = config.dim;
        const size_t hiddenDim = config.hiddenDim;
        const size_t attSize = static_cast<size_t>(config.headCount) * config.seqLen;
        const size_t cacheSize = static_cast<size_t>(config.layerCount) * config.seqLen * config.KvDim();

        // "&&" s'arrête au premier échec : si une allocation rate, les suivantes ne sont pas tentées.
        const bool allocated =
            x_.Allocate(dim, bufferCaps) &&
            xb_.Allocate(dim, bufferCaps) &&
            xb2_.Allocate(dim, bufferCaps) &&
            hb_.Allocate(hiddenDim, bufferCaps) &&
            hb2_.Allocate(hiddenDim, bufferCaps) &&
            q_.Allocate(dim, bufferCaps) &&
            att_.Allocate(attSize, bufferCaps) &&
            logits_.Allocate(config.vocabSize, bufferCaps) &&
            ropeCos_.Allocate(config.HeadSize() / 2, bufferCaps) &&
            ropeSin_.Allocate(config.HeadSize() / 2, bufferCaps) &&
            keyCache_.Allocate(cacheSize, MALLOC_CAP_SPIRAM) &&
            valueCache_.Allocate(cacheSize, MALLOC_CAP_SPIRAM);

        bufferBytes_ = (4 * dim + 2 * hiddenDim + attSize + config.vocabSize) * sizeof(float);
        kvCacheBytes_ = 2 * cacheSize * sizeof(float);
        return allocated;
    }

    std::span<float> Transformer::Forward(int token, int position, bool needLogits)
    {
        const int dim = config_.dim;
        const int hiddenDim = config_.hiddenDim;
        const int headSize = config_.HeadSize();
        const int kvDim = config_.KvDim();
        const int seqLen = config_.seqLen;
        const int kvMul = config_.headCount / config_.kvHeadCount;   // GQA : têtes Q par tête KV

        // Contrôles. En C# c'étaient des exceptions ; ici on renvoie une vue vide : {}.
        if (token < 0 || token >= config_.vocabSize || position < 0 || position >= seqLen ||
            position > cachedPositions_)
        {
            return {};
        }

        std::span<float> x = x_.Span();
        std::span<float> xb = xb_.Span();

        // Angles de RoPE : les mêmes pour toutes les couches, calculés une fois par token.
        MathOps::RopeAngles(ropeCos_.Span(), ropeSin_.Span(), position, headSize);

        // 1. Embedding : recopier la ligne du token dans x (x sera modifié, pas les poids).
        const std::span<const float> embedding = weights_.TokenEmbedding(token);
        std::memcpy(x.data(), embedding.data(), dim * sizeof(float));

        // 2. Les couches : x += attention(x), puis x += mlp(x).
        for (int layer = 0; layer < config_.layerCount; layer++)
        {
            // ---- 2a. Attention -------------------------------------------------
            MathOps::RmsNorm(xb, x, weights_.RmsAttWeight(layer));

            // Emplacement de CE token dans le cache KV de CETTE couche.
            const size_t layerOffset = static_cast<size_t>(layer) * seqLen * kvDim;
            std::span<float> k = keyCache_.Span(layerOffset + static_cast<size_t>(position) * kvDim, kvDim);
            std::span<float> v = valueCache_.Span(layerOffset + static_cast<size_t>(position) * kvDim, kvDim);

            // Dernière couche d'un token dont on ne lira pas les logits : seuls K et V servent
            // encore (les tokens suivants les reliront dans le cache). Tout le reste de la couche
            // ne nourrit que les logits : on ne le calcule pas.
            const bool onlyFillCache = !needLogits && layer == config_.layerCount - 1;

            // Q, K, V du token. K et V sont écrits directement dans le cache.
            if (!onlyFillCache)
            {
                MathOps::MatMul(q_.Span(), xb, weights_.Wq(layer), dim, dim);
            }
            MathOps::MatMul(k, xb, weights_.Wk(layer), dim, kvDim);
            MathOps::MatMul(v, xb, weights_.Wv(layer), dim, kvDim);

            // RoPE sur Q et K (pas sur V).
            MathOps::RopeRotate(k, ropeCos_.Span(), ropeSin_.Span(), headSize);
            if (onlyFillCache)
            {
                cachedPositions_ = position + 1;
                return logits_.Span();
            }

            MathOps::RopeRotate(q_.Span(), ropeCos_.Span(), ropeSin_.Span(), headSize);

            const float sqrtHeadSize = sqrtf(static_cast<float>(headSize));

            for (int head = 0; head < config_.headCount; head++)
            {
                // Pointeurs bruts dans les boucles chaudes (voir MathOps::MatMul).
                const float* q = q_.Data() + head * headSize;
                std::span<float> att = att_.Span(static_cast<size_t>(head) * seqLen, position + 1);
                const size_t kvHeadOffset = static_cast<size_t>(head / kvMul) * headSize;

                // Comparer la requête à la clé de chaque token déjà vu, soi-même compris.
                for (int t = 0; t <= position; t++)
                {
                    const float* keyAtT = keyCache_.Data() + layerOffset + static_cast<size_t>(t) * kvDim + kvHeadOffset;

                    float score = 0.0f;
                    for (int i = 0; i < headSize; i++)
                    {
                        score += q[i] * keyAtT[i];
                    }

                    att[t] = score / sqrtHeadSize;
                }

                MathOps::Softmax(att);

                // Moyenne pondérée des valeurs V, écrite dans la tranche de xb de cette tête.
                float* headOutput = xb_.Data() + head * headSize;
                std::memset(headOutput, 0, headSize * sizeof(float));
                for (int t = 0; t <= position; t++)
                {
                    const float* valueAtT = valueCache_.Data() + layerOffset + static_cast<size_t>(t) * kvDim + kvHeadOffset;
                    const float weight = att[t];
                    for (int i = 0; i < headSize; i++)
                    {
                        headOutput[i] += weight * valueAtT[i];
                    }
                }
            }

            // Recombiner les têtes, puis connexion résiduelle.
            MathOps::MatMul(xb2_.Span(), xb, weights_.Wo(layer), dim, dim);
            for (int i = 0; i < dim; i++)
            {
                x[i] += xb2_.Data()[i];
            }

            // ---- 2b. MLP : w2( silu(w1(x)) * w3(x) ) --------------------------------
            MathOps::RmsNorm(xb, x, weights_.RmsFfnWeight(layer));

            MathOps::MatMul(hb_.Span(), xb, weights_.W1(layer), dim, hiddenDim);
            MathOps::MatMul(hb2_.Span(), xb, weights_.W3(layer), dim, hiddenDim);
            MathOps::SwiGlu(hb_.Span(), hb2_.Span());
            MathOps::MatMul(xb, hb_.Span(), weights_.W2(layer), hiddenDim, dim);

            for (int i = 0; i < dim; i++)
            {
                x[i] += xb[i];
            }
        }

        // 3. Normalisation finale (en place) puis classifier : dim → vocab_size.
        MathOps::RmsNorm(x, x, weights_.RmsFinalWeight());
        MathOps::MatMul(logits_.Span(), x, weights_.Wcls(), dim, config_.vocabSize);

        cachedPositions_ = position + 1;
        return logits_.Span();
    }

} // namespace companion::llm
