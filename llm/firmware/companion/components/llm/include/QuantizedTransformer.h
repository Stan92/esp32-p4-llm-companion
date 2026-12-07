// ============================================================================
// QuantizedTransformer.h — Le moteur int8
// ============================================================================
// Traduction de LlmLab.Inference/QuantizedTransformer.cs (et donc de runq.c).
// Même calcul que Transformer, sauf que les grandes matrices sont en int8 et
// que l'entrée de chaque multiplication est quantifiée juste avant.
// ============================================================================

#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "FloatBuffer.h"
#include "ModelConfig.h"
#include "Transformer.h"   // ITransformer

namespace companion::llm {

    // Une matrice quantifiée lue dans le fichier : deux adresses, rien n'est copié.
    struct QuantizedTensorView
    {
        const int8_t* values = nullptr;   // les entiers
        const float* scales = nullptr;    // une échelle par groupe
    };

    class QuantizedTransformer final : public ITransformer
    {
    public:
        // Les 4 premiers octets d'un fichier int8 : « ak42 » lu comme un entier.
        static constexpr uint32_t kMagic = 0x616b3432;
        static constexpr size_t kHeaderSizeInBytes = 256;

        // Lit l'en-tête d'un fichier int8. Renvoie false si ce n'en est pas un, ou s'il est incohérent.
        //   config, groupSize : remplis en cas de succès
        //   modelBytes        : taille totale du fichier, calculée d'après la configuration
        static bool ReadHeader(const uint8_t* data, size_t size,
                               ModelConfig& config, int& groupSize, size_t& modelBytes);

        // Prépare le modèle. "data" pointe sur le début du fichier (en-tête compris), en flash ou en PSRAM.
        bool Init(const ModelConfig& config, int groupSize, const uint8_t* data, uint32_t bufferCaps);

        const ModelConfig& Config() const override { return config_; }
        std::span<float> Forward(int token, int position, bool needLogits = true) override;
        size_t BufferBytes() const override { return bufferBytes_; }
        size_t KvCacheBytes() const override { return kvCacheBytes_; }

        int GroupSize() const { return groupSize_; }

    private:
        // En dessous de ce nombre de tokens dans le contexte, l'attention est trop courte
        // pour que la partager entre deux cœurs soit rentable.
        static constexpr int kMinPositionForTwoCores = 8;

        // Le contexte passé aux deux cœurs pour l'attention d'une couche.
        struct AttentionJob
        {
            QuantizedTransformer* self;
            int layer;
            int position;
        };

        // L'attention des têtes [headBegin, headEnd) d'une couche.
        void AttendHeads(int layer, int position, int headBegin, int headEnd);

        // Fonction de partage : la part 0 fait la première moitié des têtes, la part 1 la seconde.
        // "static" : une fonction ordinaire (sans "this"), comme l'exige ParallelRunner.
        static void AttentionHalf(void* context, int part);

        ModelConfig config_;
        int groupSize_ = 0;

        // Poids : des vues sur le fichier.
        const float* rmsAttWeights_ = nullptr;    // (couches × dim)
        const float* rmsFfnWeights_ = nullptr;    // (couches × dim)
        const float* rmsFinalWeight_ = nullptr;   // (dim)
        QuantizedTensorView tokens_;              // table d'embeddings quantifiée
        QuantizedTensorView wcls_;                // classifier
        // std::vector : tableau de taille variable (≈ List<T>) ; un élément par couche.
        std::vector<QuantizedTensorView> wq_, wk_, wv_, wo_, w1_, w2_, w3_;

        // Table d'embeddings remise en float au chargement (sert à recopier une ligne dans x).
        FloatBuffer tokenEmbeddings_;

        // Tampons de travail.
        FloatBuffer x_, xb_, xb2_, hb_, hb2_, q_, att_, logits_;
        FloatBuffer xqScales_, hqScales_;         // échelles des entrées quantifiées
        FloatBuffer ropeCos_, ropeSin_;           // angles de RoPE du token courant (head_size / 2 valeurs)
        Int8Buffer xqValues_, hqValues_;          // entiers des entrées quantifiées (alignés sur 16 octets)
        FloatBuffer keyCache_, valueCache_;

        int cachedPositions_ = 0;
        size_t bufferBytes_ = 0;
        size_t kvCacheBytes_ = 0;
    };

} // namespace companion::llm
