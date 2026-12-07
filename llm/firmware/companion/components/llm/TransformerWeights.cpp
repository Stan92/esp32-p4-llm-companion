// ============================================================================
// TransformerWeights.cpp — Calcul de l'emplacement de chaque tableau de poids
// ============================================================================

#include "TransformerWeights.h"

namespace companion::llm {

    TransformerWeights::TransformerWeights(const ModelConfig& config, const float* data)
        // Liste d'initialisation : les membres reçoivent leur valeur AVANT le corps
        // du constructeur. C'est la façon idiomatique d'initialiser en C++.
        : data_(data),
          dim_(config.dim),
          hiddenDim_(config.hiddenDim),
          kvDim_(config.KvDim()),
          vocabSize_(config.vocabSize)
    {
        const size_t layers = config.layerCount;

        // Même ordre que memory_map_weights() de run.c et que le constructeur C#.
        size_t offset = 0;

        tokenEmbeddingOffset_ = offset;            // (vocab_size, dim)
        offset += vocabSize_ * dim_;

        rmsAttOffset_ = offset;                    // (couches, dim)
        offset += layers * dim_;

        wqOffset_ = offset;                        // (couches, dim lignes, dim colonnes)
        offset += layers * dim_ * dim_;

        wkOffset_ = offset;                        // (couches, kv_dim lignes, dim colonnes)
        offset += layers * kvDim_ * dim_;

        wvOffset_ = offset;                        // (couches, kv_dim lignes, dim colonnes)
        offset += layers * kvDim_ * dim_;

        woOffset_ = offset;                        // (couches, dim lignes, dim colonnes)
        offset += layers * dim_ * dim_;

        rmsFfnOffset_ = offset;                    // (couches, dim)
        offset += layers * dim_;

        w1Offset_ = offset;                        // (couches, hidden_dim lignes, dim colonnes)
        offset += layers * hiddenDim_ * dim_;

        w2Offset_ = offset;                        // (couches, dim lignes, hidden_dim colonnes)
        offset += layers * dim_ * hiddenDim_;

        w3Offset_ = offset;                        // (couches, hidden_dim lignes, dim colonnes)
        offset += layers * hiddenDim_ * dim_;

        rmsFinalOffset_ = offset;                  // (dim)
        offset += dim_;

        // Deux tables de RoPE précalculées, présentes dans le fichier mais inutilisées
        // (on recalcule les rotations à la volée) : on les saute.
        offset += static_cast<size_t>(config.seqLen) * config.HeadSize() / 2;   // freq_cis_real
        offset += static_cast<size_t>(config.seqLen) * config.HeadSize() / 2;   // freq_cis_imag

        // Classifier partagé : il relit la table d'embeddings au lieu d'avoir ses propres poids.
        wclsOffset_ = config.sharedClassifier ? tokenEmbeddingOffset_ : offset;
    }

    std::span<const float> TransformerWeights::TokenEmbedding(int token) const
    {
        return {data_ + tokenEmbeddingOffset_ + static_cast<size_t>(token) * dim_, dim_};
    }

} // namespace companion::llm
