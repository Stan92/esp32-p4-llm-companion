// ============================================================================
// Transformer.h — Le forward pass : un token entre, les logits sortent
// ============================================================================
// Traduction de LlmLab.Inference/Transformer.cs, où le calcul est expliqué pas à pas.
// ============================================================================

#pragma once

#include <cstdint>
#include <span>

#include "FloatBuffer.h"
#include "ModelConfig.h"
#include "TransformerWeights.h"

namespace companion::llm {

    // Interface commune aux deux moteurs (float et int8), comme ITransformer en C#.
    // En C++, une interface est une classe dont les méthodes sont « virtuelles pures » (= 0).
    class ITransformer
    {
    public:
        virtual ~ITransformer() = default;   // destructeur virtuel : obligatoire dans une interface

        virtual const ModelConfig& Config() const = 0;
        // needLogits = false : l'appelant ne lira pas les logits (c'est le cas pendant la lecture
        // de l'entrée, où le token suivant est déjà connu). Le moteur peut alors s'arrêter dès que
        // le cache KV de ce token est rempli. Les logits renvoyés sont dans ce cas sans signification.
        virtual std::span<float> Forward(int token, int position, bool needLogits = true) = 0;
        virtual size_t BufferBytes() const = 0;
        virtual size_t KvCacheBytes() const = 0;
    };

    // "final" : personne ne dérive de cette classe (≈ sealed). "override" sur une méthode :
    // le compilateur vérifie qu'elle remplace bien une méthode de l'interface.
    class Transformer final : public ITransformer
    {
    public:
        Transformer() = default;

        // Prépare le modèle : retient où sont les poids et alloue les tampons de travail.
        //   weights     : adresse du premier poids (flash projetée ou copie en PSRAM)
        //   bufferCaps  : mémoire des petits tampons de travail (MALLOC_CAP_SPIRAM ou MALLOC_CAP_INTERNAL)
        // Le cache KV, lui, va toujours en PSRAM : c'est le seul gros tampon.
        // Renvoie false si une allocation échoue.
        bool Init(const ModelConfig& config, const float* weights, uint32_t bufferCaps);

        const ModelConfig& Config() const override { return config_; }

        // Calcule les logits du token placé à cette position.
        // Les positions doivent être présentées dans l'ordre (0, 1, 2…) ; revenir à 0
        // recommence un nouveau texte. Renvoie une vue VIDE si la position est invalide.
        // La vue pointe sur un tampon interne, réécrit à l'appel suivant.
        std::span<float> Forward(int token, int position, bool needLogits = true) override;

        // Mémoire occupée par les tampons de travail et par le cache KV, en octets.
        size_t BufferBytes() const override { return bufferBytes_; }
        size_t KvCacheBytes() const override { return kvCacheBytes_; }

    private:
        ModelConfig config_;
        TransformerWeights weights_;

        // Tampons de travail, mêmes noms que dans run.c et dans le C#.
        FloatBuffer x_;        // (dim)        le vecteur courant
        FloatBuffer xb_;       // (dim)        tampon
        FloatBuffer xb2_;      // (dim)        second tampon
        FloatBuffer hb_;       // (hidden_dim) tampon du MLP
        FloatBuffer hb2_;      // (hidden_dim) second tampon du MLP
        FloatBuffer q_;        // (dim)        requête du token courant
        FloatBuffer att_;      // (têtes × seq_len) scores d'attention
        FloatBuffer logits_;   // (vocab_size) le résultat
        FloatBuffer ropeCos_;  // (head_size / 2) angles de RoPE du token courant
        FloatBuffer ropeSin_;

        // Cache KV : [couche][position][kv_dim], rangé à plat.
        FloatBuffer keyCache_;
        FloatBuffer valueCache_;

        int cachedPositions_ = 0;   // nombre de positions valides dans le cache
        size_t bufferBytes_ = 0;
        size_t kvCacheBytes_ = 0;
    };

} // namespace companion::llm
