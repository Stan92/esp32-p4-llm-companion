// ============================================================================
// FloatBuffer.h — Un tableau de float alloué dans la mémoire de son choix
// ============================================================================
// La carte a deux mémoires vives :
//   - la RAM interne  : quelques centaines de Ko, très rapide ;
//   - la PSRAM externe : 32 Mo, plus lente (reliée à la puce par un bus).
// "new float[n]" ne permet pas de choisir. heap_caps_malloc, lui, prend en
// paramètre les « capacités » voulues (MALLOC_CAP_SPIRAM, MALLOC_CAP_INTERNAL).
//
// Cette petite classe range l'appel et sa libération au même endroit (RAII) :
// on ne peut pas oublier le free, et aucun "new"/"delete" nu ne traîne dans le code.
// Comparaison C# : un float[] dont on choisirait le tas, libéré par Dispose().
// ============================================================================

#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

#include "esp_heap_caps.h"

namespace companion::llm {

    class FloatBuffer
    {
    public:
        FloatBuffer() = default;

        ~FloatBuffer() { Free(); }

        // Pas de copie (deux objets libéreraient la même mémoire).
        FloatBuffer(const FloatBuffer&) = delete;
        FloatBuffer& operator=(const FloatBuffer&) = delete;

        // Alloue "count" float mis à zéro dans la mémoire désignée par "caps".
        // Renvoie false si la mémoire manque (à vérifier : pas d'exception ici).
        bool Allocate(size_t count, uint32_t caps)
        {
            Free();
            // Aligné sur 16 octets : une adresse « ronde », utile plus tard pour les
            // instructions vectorielles, et sans coût aujourd'hui.
            data_ = static_cast<float*>(heap_caps_aligned_alloc(16, count * sizeof(float), caps));
            if (data_ == nullptr)
            {
                return false;
            }

            std::memset(data_, 0, count * sizeof(float));
            size_ = count;
            return true;
        }

        void Free()
        {
            if (data_ != nullptr)
            {
                heap_caps_free(data_);
                data_ = nullptr;
                size_ = 0;
            }
        }

        float* Data() { return data_; }
        const float* Data() const { return data_; }
        size_t Size() const { return size_; }

        // Vue sur tout le tableau, ou sur une tranche (≈ AsSpan(start, length) en C#).
        std::span<float> Span() { return {data_, size_}; }
        std::span<float> Span(size_t start, size_t length) { return {data_ + start, length}; }

    private:
        float* data_ = nullptr;
        size_t size_ = 0;
    };

    // La même chose pour des entiers de 8 bits (les entrées quantifiées du moteur int8).
    // L'alignement sur 16 octets est ici indispensable : les instructions vectorielles
    // chargent 16 octets à la fois depuis une adresse multiple de 16.
    class Int8Buffer
    {
    public:
        Int8Buffer() = default;
        ~Int8Buffer() { Free(); }
        Int8Buffer(const Int8Buffer&) = delete;
        Int8Buffer& operator=(const Int8Buffer&) = delete;

        bool Allocate(size_t count, uint32_t caps)
        {
            Free();
            // Taille arrondie au multiple de 16 supérieur : un chargement de 16 octets ne dépasse jamais.
            const size_t bytes = (count + 15) / 16 * 16;
            data_ = static_cast<int8_t*>(heap_caps_aligned_alloc(16, bytes, caps));
            if (data_ == nullptr)
            {
                return false;
            }

            std::memset(data_, 0, bytes);
            size_ = count;
            return true;
        }

        void Free()
        {
            if (data_ != nullptr)
            {
                heap_caps_free(data_);
                data_ = nullptr;
                size_ = 0;
            }
        }

        int8_t* Data() { return data_; }
        size_t Size() const { return size_; }

    private:
        int8_t* data_ = nullptr;
        size_t size_ = 0;
    };

} // namespace companion::llm
