// ============================================================================
// ModelConfig.cpp — Lecture de l'en-tête du modèle
// ============================================================================

#include "ModelConfig.h"

#include <cstdlib>   // std::abs
#include <cstring>   // std::memcpy

namespace companion::llm {

    bool ModelConfig::Read(const uint8_t* data, size_t size, ModelConfig& out)
    {
        if (data == nullptr || size < kHeaderSizeInBytes)
        {
            return false;
        }

        // memcpy plutôt qu'un cast "(int32_t*)data" : rien ne garantit que l'adresse
        // soit un multiple de 4, et lire un entier à une adresse non alignée est un
        // comportement indéfini en C++. memcpy copie octet par octet, c'est toujours
        // correct (et le compilateur le transforme en simple lecture quand il le peut).
        // C'est l'équivalent de BinaryReader.ReadInt32() appelé 7 fois.
        int32_t header[7];
        std::memcpy(header, data, sizeof(header));

        ModelConfig config;
        config.dim = header[0];
        config.hiddenDim = header[1];
        config.layerCount = header[2];
        config.headCount = header[3];
        config.kvHeadCount = header[4];
        // Astuce du format : un vocab_size négatif signale un classifier NON partagé.
        config.sharedClassifier = header[5] > 0;
        config.vocabSize = std::abs(header[5]);
        config.seqLen = header[6];

        // Contrôles de cohérence. Les bornes hautes servent surtout à reconnaître
        // une partition vide : 0xFFFFFFFF se lit -1, et des octets au hasard
        // donneraient des tailles absurdes.
        const bool positive = config.dim > 0 && config.hiddenDim > 0 && config.layerCount > 0 &&
                              config.headCount > 0 && config.kvHeadCount > 0 &&
                              config.vocabSize > 0 && config.seqLen > 0;
        const bool plausible = config.dim <= 4096 && config.hiddenDim <= 16384 &&
                               config.layerCount <= 64 && config.vocabSize <= 65536 &&
                               config.seqLen <= 4096;
        if (!positive || !plausible)
        {
            return false;
        }

        if (config.dim % config.headCount != 0 || config.headCount % config.kvHeadCount != 0)
        {
            return false;
        }

        out = config;   // Copie de la struct entière (les struct C++ se copient comme en C#)
        return true;
    }

    size_t ModelConfig::ExpectedWeightCount() const
    {
        // size_t : entier non signé de la taille d'une adresse (32 bits sur l'ESP32-P4).
        // On convertit dès le départ pour que les multiplications ne débordent pas d'un int.
        const size_t d = dim;
        const size_t h = hiddenDim;
        const size_t layers = layerCount;
        const size_t kv = KvDim();

        size_t total = 0;
        total += static_cast<size_t>(vocabSize) * d;   // table d'embeddings
        total += layers * d;                            // rms_att_weight
        total += layers * d * d;                        // wq
        total += layers * kv * d;                       // wk
        total += layers * kv * d;                       // wv
        total += layers * d * d;                        // wo
        total += layers * d;                            // rms_ffn_weight
        total += layers * h * d;                        // w1
        total += layers * d * h;                        // w2
        total += layers * h * d;                        // w3
        total += d;                                     // rms_final_weight
        total += static_cast<size_t>(seqLen) * HeadSize() / 2;   // freq_cis_real (inutilisé)
        total += static_cast<size_t>(seqLen) * HeadSize() / 2;   // freq_cis_imag (inutilisé)
        if (!sharedClassifier)
        {
            total += static_cast<size_t>(vocabSize) * d;
        }

        return total;
    }

} // namespace companion::llm
