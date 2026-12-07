// ============================================================================
// TransformerWeights.h — Les poids du modèle, découpés en tableaux nommés
// ============================================================================
// Traduction de LlmLab.Inference/TransformerWeights.cs.
//
// Le fichier modèle est une seule longue suite de float. Cette classe ne copie
// rien : elle retient l'adresse du premier float et calcule où commence chaque
// tableau (wq, wk, w1…). Chaque accesseur renvoie une vue (std::span) dessus.
//
// Différence avec le C# : là-bas, la classe POSSÉDAIT un float[] chargé depuis
// le fichier. Ici elle ne possède rien : elle pointe vers la flash (ou vers une
// copie en PSRAM), dont la durée de vie est gérée par LlmEngine.
// ============================================================================

#pragma once

#include <cstddef>
#include <span>

#include "ModelConfig.h"

namespace companion::llm {

    class TransformerWeights
    {
    public:
        TransformerWeights() = default;

        // data : adresse du premier poids (juste après l'en-tête de 28 octets).
        // L'appelant garantit qu'il y a config.ExpectedWeightCount() float à cette adresse.
        TransformerWeights(const ModelConfig& config, const float* data);

        // La ligne « token » de la table d'embeddings (dim nombres).
        std::span<const float> TokenEmbedding(int token) const;

        // Les tableaux d'une couche. Tailles : voir les commentaires du .cpp.
        std::span<const float> RmsAttWeight(int layer) const { return PerLayer(rmsAttOffset_, layer, dim_); }
        std::span<const float> Wq(int layer) const { return PerLayer(wqOffset_, layer, dim_ * dim_); }
        std::span<const float> Wk(int layer) const { return PerLayer(wkOffset_, layer, kvDim_ * dim_); }
        std::span<const float> Wv(int layer) const { return PerLayer(wvOffset_, layer, kvDim_ * dim_); }
        std::span<const float> Wo(int layer) const { return PerLayer(woOffset_, layer, dim_ * dim_); }
        std::span<const float> RmsFfnWeight(int layer) const { return PerLayer(rmsFfnOffset_, layer, dim_); }
        std::span<const float> W1(int layer) const { return PerLayer(w1Offset_, layer, hiddenDim_ * dim_); }
        std::span<const float> W2(int layer) const { return PerLayer(w2Offset_, layer, dim_ * hiddenDim_); }
        std::span<const float> W3(int layer) const { return PerLayer(w3Offset_, layer, hiddenDim_ * dim_); }

        // Les tableaux uniques (pas un par couche).
        std::span<const float> RmsFinalWeight() const { return {data_ + rmsFinalOffset_, dim_}; }
        std::span<const float> Wcls() const { return {data_ + wclsOffset_, vocabSize_ * dim_}; }

    private:
        // Le tableau n° "layer" d'un groupe dont chaque élément fait "size" float.
        std::span<const float> PerLayer(size_t offset, int layer, size_t size) const
        {
            // { adresse, longueur } construit le std::span renvoyé.
            return {data_ + offset + static_cast<size_t>(layer) * size, size};
        }

        const float* data_ = nullptr;

        size_t dim_ = 0;
        size_t hiddenDim_ = 0;
        size_t kvDim_ = 0;
        size_t vocabSize_ = 0;

        // Position (en nombre de float) du début de chaque groupe de tableaux.
        size_t tokenEmbeddingOffset_ = 0;
        size_t rmsAttOffset_ = 0;
        size_t wqOffset_ = 0;
        size_t wkOffset_ = 0;
        size_t wvOffset_ = 0;
        size_t woOffset_ = 0;
        size_t rmsFfnOffset_ = 0;
        size_t w1Offset_ = 0;
        size_t w2Offset_ = 0;
        size_t w3Offset_ = 0;
        size_t rmsFinalOffset_ = 0;
        size_t wclsOffset_ = 0;
    };

} // namespace companion::llm
