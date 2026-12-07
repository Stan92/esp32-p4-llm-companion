// ============================================================================
// ModelStorage.h — Une partition de la flash, lisible comme un tableau d'octets
// ============================================================================
// La carte n'a pas de disque ni de fichiers : le modèle est écrit tel quel dans
// une partition de la mémoire flash. Cette classe « projette » la partition en
// mémoire (mmap) : on obtient une adresse, et lire à cette adresse lit la flash.
// Aucune copie, aucune RAM consommée.
//
// Comparaison C# : MemoryMappedFile + MemoryMappedViewAccessor.
//
// RAII (Resource Acquisition Is Initialization) : la ressource est libérée dans
// le DESTRUCTEUR, appelé automatiquement quand l'objet sort de sa portée.
// C'est le "using" / IDisposable du C#, mais sans avoir à écrire "using".
// ============================================================================

#pragma once

#include <cstddef>
#include <cstdint>

#include "esp_partition.h"   // esp_partition_mmap_handle_t

namespace companion::llm {

    class ModelStorage
    {
    public:
        ModelStorage() = default;

        // Destructeur : annule la projection si elle existe.
        ~ModelStorage();

        // Interdire la copie : deux objets libéreraient la même projection.
        // "= delete" supprime la méthode ; toute tentative de copie est une erreur de compilation.
        ModelStorage(const ModelStorage&) = delete;
        ModelStorage& operator=(const ModelStorage&) = delete;

        // Trouve la partition de données portant ce nom et la projette en mémoire.
        // Renvoie false (et écrit un log) si elle est introuvable ou si la projection échoue.
        bool Open(const char* partitionLabel);

        // Libère la projection (appelé aussi par le destructeur).
        void Close();

        // Adresse du premier octet de la partition, ou nullptr si rien n'est ouvert.
        const uint8_t* Data() const { return data_; }

        // Taille de la PARTITION en octets (le fichier qu'elle contient peut être plus court).
        size_t Size() const { return size_; }

    private:
        // Convention du projet : membres privés suffixés "_".
        const uint8_t* data_ = nullptr;
        size_t size_ = 0;
        esp_partition_mmap_handle_t handle_ = 0;   // « ticket » à rendre pour annuler la projection
        bool mapped_ = false;
    };

} // namespace companion::llm
