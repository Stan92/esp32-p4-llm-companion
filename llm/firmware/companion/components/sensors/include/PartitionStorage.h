// ============================================================================
// PartitionStorage.h — Une partition de la flash, pour le journal des mesures
// ============================================================================
// La réalisation « vraie carte » de IHistoryStorage : elle retrouve une partition
// par son nom dans la table des partitions (partitions.csv) et y lit, écrit et
// efface par les fonctions esp_partition d'ESP-IDF.
//
// Ces fonctions comptent les positions à partir du début de LA PARTITION, et
// refusent d'en sortir : le journal ne peut donc pas abîmer le modèle ou le
// programme, rangés ailleurs dans la flash.
// ============================================================================
#pragma once

#include "IHistoryStorage.h"

#include "esp_partition.h"   // esp_partition_t

namespace companion::sensors {

    class PartitionStorage : public IHistoryStorage
    {
    public:
        // "label" : le nom de la partition dans partitions.csv. La recherche se fait
        // au premier usage, pas ici : le constructeur d'un objet global s'exécute
        // avant que le système soit prêt.
        explicit PartitionStorage(const char* label) : label_(label) {}

        size_t Size() const override;
        bool Read(size_t offset, void* destination, size_t length) override;
        bool Write(size_t offset, const void* source, size_t length) override;
        bool Erase(size_t offset, size_t length) override;

    private:
        // Renvoie la partition, en la cherchant la première fois. nullptr si elle
        // n'existe pas. « mutable » ci-dessous : Size() est « const » mais a le droit
        // de retenir le résultat de la recherche.
        const esp_partition_t* Partition() const;

        const char* label_;
        mutable const esp_partition_t* partition_ = nullptr;
        mutable bool searched_ = false;
    };

} // namespace companion::sensors
