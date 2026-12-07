// ============================================================================
// QuantizedTransformer.cpp — Le moteur int8
// ============================================================================

#include "QuantizedTransformer.h"

#include <cmath>
#include <cstring>

#include "MathOps.h"
#include "ParallelRunner.h"
#include "Profiler.h"
#include "QuantizedOps.h"
#include "esp_heap_caps.h"

namespace companion::llm {

    namespace {

        // Taille en octets d'une matrice quantifiée : "size" entiers + une échelle (float) par groupe.
        size_t TensorBytes(size_t size, int groupSize)
        {
            return size + size / groupSize * sizeof(float);
        }

        // Lit une matrice à l'adresse "cursor" puis avance "cursor" (comme init_quantized_tensors de runq.c).
        // "const uint8_t*&" : référence sur un pointeur, pour que la fonction puisse le faire avancer.
        QuantizedTensorView NextTensor(const uint8_t*& cursor, size_t size, int groupSize)
        {
            QuantizedTensorView view;
            view.values = reinterpret_cast<const int8_t*>(cursor);
            cursor += size;
            view.scales = reinterpret_cast<const float*>(cursor);
            cursor += size / groupSize * sizeof(float);
            return view;
        }

    } // namespace

    bool QuantizedTransformer::ReadHeader(const uint8_t* data, size_t size,
                                          ModelConfig& config, int& groupSize, size_t& modelBytes)
    {
        if (data == nullptr || size < kHeaderSizeInBytes)
        {
            return false;
        }

        // En-tête : nombre magique (4 octets), version (4), les 7 entiers habituels (28),
        // un octet « classifier partagé », la taille de groupe (4), puis du remplissage.
        uint32_t magic = 0;
        int32_t version = 0;
        std::memcpy(&magic, data, sizeof(magic));
        std::memcpy(&version, data + 4, sizeof(version));
        if (magic != kMagic || version != 2)
        {
            return false;
        }

        ModelConfig read;
        if (!ModelConfig::Read(data + 8, size - 8, read))
        {
            return false;
        }

        read.sharedClassifier = data[36] != 0;
        int32_t group = 0;
        std::memcpy(&group, data + 37, sizeof(group));   // adresse impaire : memcpy obligatoire

        // dim et hidden_dim doivent être des multiples de la taille de groupe (voir QuantizedOps::MatMul).
        // Multiple de 4 : garantit que les échelles (float) tombent à des adresses alignées.
        if (group < 4 || group % 4 != 0 || read.dim % group != 0 || read.hiddenDim % group != 0)
        {
            return false;
        }

        const size_t dim = read.dim;
        const size_t hidden = read.hiddenDim;
        const size_t layers = read.layerCount;
        const size_t kv = read.KvDim();
        const size_t vocab = read.vocabSize;

        size_t bytes = kHeaderSizeInBytes;
        bytes += (2 * layers + 1) * dim * sizeof(float);          // normalisations
        bytes += TensorBytes(vocab * dim, group);                  // table d'embeddings
        bytes += layers * 2 * TensorBytes(dim * dim, group);       // wq, wo
        bytes += layers * 2 * TensorBytes(dim * kv, group);        // wk, wv
        bytes += layers * 3 * TensorBytes(dim * hidden, group);    // w1, w2, w3
        if (!read.sharedClassifier)
        {
            bytes += TensorBytes(vocab * dim, group);
        }

        config = read;
        groupSize = group;
        modelBytes = bytes;
        return true;
    }

    bool QuantizedTransformer::Init(const ModelConfig& config, int groupSize, const uint8_t* data, uint32_t bufferCaps)
    {
        config_ = config;
        groupSize_ = groupSize;
        cachedPositions_ = 0;

        const size_t dim = config.dim;
        const size_t hidden = config.hiddenDim;
        const size_t layers = config.layerCount;
        const size_t kv = config.KvDim();
        const size_t vocab = config.vocabSize;

        // ---- Repérer les poids dans le fichier --------------------------------------
        const uint8_t* cursor = data + kHeaderSizeInBytes;

        rmsAttWeights_ = reinterpret_cast<const float*>(cursor);
        cursor += layers * dim * sizeof(float);
        rmsFfnWeights_ = reinterpret_cast<const float*>(cursor);
        cursor += layers * dim * sizeof(float);
        rmsFinalWeight_ = reinterpret_cast<const float*>(cursor);
        cursor += dim * sizeof(float);

        tokens_ = NextTensor(cursor, vocab * dim, groupSize);

        // Lit "layers" matrices de même taille à la suite (fonction locale = lambda).
        // [&] : la lambda peut utiliser les variables locales (cursor, layers, groupSize).
        auto readPerLayer = [&](std::vector<QuantizedTensorView>& target, size_t sizeEach)
        {
            target.clear();
            for (size_t layer = 0; layer < layers; layer++)
            {
                target.push_back(NextTensor(cursor, sizeEach, groupSize));
            }
        };

        readPerLayer(wq_, dim * dim);
        readPerLayer(wk_, dim * kv);
        readPerLayer(wv_, dim * kv);
        readPerLayer(wo_, dim * dim);
        readPerLayer(w1_, dim * hidden);
        readPerLayer(w2_, hidden * dim);
        readPerLayer(w3_, dim * hidden);
        wcls_ = config.sharedClassifier ? tokens_ : NextTensor(cursor, vocab * dim, groupSize);

        // ---- Allouer les tampons --------------------------------------------------------
        const size_t attSize = static_cast<size_t>(config.headCount) * config.seqLen;
        const size_t cacheSize = layers * config.seqLen * kv;

        const bool allocated =
            tokenEmbeddings_.Allocate(vocab * dim, MALLOC_CAP_SPIRAM) &&
            x_.Allocate(dim, bufferCaps) &&
            xb_.Allocate(dim, bufferCaps) &&
            xb2_.Allocate(dim, bufferCaps) &&
            hb_.Allocate(hidden, bufferCaps) &&
            hb2_.Allocate(hidden, bufferCaps) &&
            q_.Allocate(dim, bufferCaps) &&
            att_.Allocate(attSize, bufferCaps) &&
            logits_.Allocate(vocab, bufferCaps) &&
            xqValues_.Allocate(dim, bufferCaps) &&
            hqValues_.Allocate(hidden, bufferCaps) &&
            ropeCos_.Allocate(config.HeadSize() / 2, bufferCaps) &&
            ropeSin_.Allocate(config.HeadSize() / 2, bufferCaps) &&
            xqScales_.Allocate(dim / groupSize, bufferCaps) &&
            hqScales_.Allocate(hidden / groupSize, bufferCaps) &&
            keyCache_.Allocate(cacheSize, MALLOC_CAP_SPIRAM) &&
            valueCache_.Allocate(cacheSize, MALLOC_CAP_SPIRAM);
        if (!allocated)
        {
            return false;
        }

        // La table d'embeddings sert à recopier une ligne dans x : on la remet en float une fois.
        QuantizedOps::Dequantize(tokenEmbeddings_.Data(), tokens_.values, tokens_.scales,
                                 static_cast<int>(vocab * dim), groupSize);

        bufferBytes_ = (4 * dim + 2 * hidden + attSize + vocab) * sizeof(float) + dim + hidden +
                       vocab * dim * sizeof(float);
        kvCacheBytes_ = 2 * cacheSize * sizeof(float);
        return true;
    }

    void QuantizedTransformer::AttentionHalf(void* context, int part)
    {
        const AttentionJob& job = *static_cast<const AttentionJob*>(context);
        const int middle = job.self->config_.headCount / 2;
        job.self->AttendHeads(job.layer, job.position,
                              part == 0 ? 0 : middle,
                              part == 0 ? middle : job.self->config_.headCount);
    }

    void QuantizedTransformer::AttendHeads(int layer, int position, int headBegin, int headEnd)
    {
        const int headSize = config_.HeadSize();
        const int kvDim = config_.KvDim();
        const int seqLen = config_.seqLen;
        const int kvMul = config_.headCount / config_.kvHeadCount;
        const size_t layerOffset = static_cast<size_t>(layer) * seqLen * kvDim;
        float* xb = xb_.Data();

        const float sqrtHeadSize = sqrtf(static_cast<float>(headSize));
        for (int head = headBegin; head < headEnd; head++)
        {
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
            float* headOutput = xb + head * headSize;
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
    }

    std::span<float> QuantizedTransformer::Forward(int token, int position, bool needLogits)
    {
        const int dim = config_.dim;
        const int hiddenDim = config_.hiddenDim;
        const int headSize = config_.HeadSize();
        const int kvDim = config_.KvDim();
        const int seqLen = config_.seqLen;
        const int gs = groupSize_;

        if (token < 0 || token >= config_.vocabSize || position < 0 || position >= seqLen ||
            position > cachedPositions_)
        {
            return {};
        }

        float* x = x_.Data();
        float* xb = xb_.Data();
        int8_t* xq = xqValues_.Data();
        float* xqScales = xqScales_.Data();
        const size_t dimSize = static_cast<size_t>(dim);

        // Angles de RoPE : les mêmes pour toutes les couches, calculés une fois par token.
        MathOps::RopeAngles(ropeCos_.Span(), ropeSin_.Span(), position, headSize);

        // 1. Embedding (table déjà remise en float).
        std::memcpy(x, tokenEmbeddings_.Data() + static_cast<size_t>(token) * dim, dim * sizeof(float));

        for (int layer = 0; layer < config_.layerCount; layer++)
        {
            // ---- Attention ----------------------------------------------------------
            MathOps::RmsNorm(xb_.Span(), x_.Span(), {rmsAttWeights_ + layer * dimSize, dimSize});

            const size_t layerOffset = static_cast<size_t>(layer) * seqLen * kvDim;
            float* k = keyCache_.Data() + layerOffset + static_cast<size_t>(position) * kvDim;
            float* v = valueCache_.Data() + layerOffset + static_cast<size_t>(position) * kvDim;

            // Quantifier xb UNE fois, puis s'en servir pour les trois multiplications.
            // Les accolades délimitent la portée de chaque chronomètre (voir Profiler.h).
            {
                ScopedTimer timer(Section::Quantize);
                QuantizedOps::Quantize(xq, xqScales, xb, dim, gs);
            }
            // Dernière couche d'un token dont on ne lira pas les logits : seuls K et V servent
            // encore (les tokens suivants les reliront dans le cache). Tout le reste de la couche
            // ne nourrit que les logits : on ne le calcule pas.
            const bool onlyFillCache = !needLogits && layer == config_.layerCount - 1;
            {
                ScopedTimer timer(Section::MatMul);
                if (!onlyFillCache)
                {
                    QuantizedOps::MatMul(q_.Data(), xq, xqScales, wq_[layer].values, wq_[layer].scales, dim, dim, gs);
                }
                QuantizedOps::MatMul(k, xq, xqScales, wk_[layer].values, wk_[layer].scales, dim, kvDim, gs);
                QuantizedOps::MatMul(v, xq, xqScales, wv_[layer].values, wv_[layer].scales, dim, kvDim, gs);
            }

            MathOps::RopeRotate({k, static_cast<size_t>(kvDim)}, ropeCos_.Span(), ropeSin_.Span(), headSize);
            if (onlyFillCache)
            {
                cachedPositions_ = position + 1;
                return logits_.Span();
            }

            MathOps::RopeRotate(q_.Span(), ropeCos_.Span(), ropeSin_.Span(), headSize);

            // L'attention reste en float : identique au moteur float. Les têtes sont indépendantes
            // les unes des autres : quand le contexte est assez long pour que cela vaille le coût
            // du réveil, on en confie la moitié à l'autre cœur.
            const int64_t attentionStart = esp_timer_get_time();
            AttentionJob job{this, layer, position};
            ParallelRunner& runner = ParallelRunner::Instance();
            if (runner.IsEnabled() && config_.headCount >= 2 && position >= kMinPositionForTwoCores)
            {
                runner.Run(AttentionHalf, &job);
            }
            else
            {
                AttendHeads(layer, position, 0, config_.headCount);
            }

            Profiler::micros[static_cast<int>(Section::Attention)] += esp_timer_get_time() - attentionStart;

            {
                ScopedTimer timer(Section::Quantize);
                QuantizedOps::Quantize(xq, xqScales, xb, dim, gs);
            }
            {
                ScopedTimer timer(Section::MatMul);
                QuantizedOps::MatMul(xb2_.Data(), xq, xqScales, wo_[layer].values, wo_[layer].scales, dim, dim, gs);
            }
            for (int i = 0; i < dim; i++)
            {
                x[i] += xb2_.Data()[i];
            }

            // ---- MLP -------------------------------------------------------------------
            MathOps::RmsNorm(xb_.Span(), x_.Span(), {rmsFfnWeights_ + layer * dimSize, dimSize});

            {
                ScopedTimer timer(Section::Quantize);
                QuantizedOps::Quantize(xq, xqScales, xb, dim, gs);
            }
            {
                ScopedTimer timer(Section::MatMul);
                QuantizedOps::MatMul(hb_.Data(), xq, xqScales, w1_[layer].values, w1_[layer].scales, dim, hiddenDim, gs);
                QuantizedOps::MatMul(hb2_.Data(), xq, xqScales, w3_[layer].values, w3_[layer].scales, dim, hiddenDim, gs);
            }
            MathOps::SwiGlu(hb_.Span(), hb2_.Span());

            {
                ScopedTimer timer(Section::Quantize);
                QuantizedOps::Quantize(hqValues_.Data(), hqScales_.Data(), hb_.Data(), hiddenDim, gs);
            }
            {
                ScopedTimer timer(Section::MatMul);
                QuantizedOps::MatMul(xb, hqValues_.Data(), hqScales_.Data(), w2_[layer].values, w2_[layer].scales, hiddenDim, dim, gs);
            }
            for (int i = 0; i < dim; i++)
            {
                x[i] += xb[i];
            }
        }

        // 3. Normalisation finale et classifier.
        MathOps::RmsNorm(x_.Span(), x_.Span(), {rmsFinalWeight_, dimSize});
        {
            ScopedTimer timer(Section::Quantize);
            QuantizedOps::Quantize(xq, xqScales, x, dim, gs);
        }
        {
            ScopedTimer timer(Section::MatMul);
            QuantizedOps::MatMul(logits_.Data(), xq, xqScales, wcls_.values, wcls_.scales, dim, config_.vocabSize, gs);
        }

        cachedPositions_ = position + 1;
        return logits_.Span();
    }

} // namespace companion::llm
