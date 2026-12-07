// ============================================================================
// ModelStorage.cpp — Projection d'une partition de la flash en mémoire
// ============================================================================

#include "ModelStorage.h"

#include "esp_log.h"

namespace companion::llm {

    static const char* TAG = "llm.storage";

    ModelStorage::~ModelStorage()
    {
        Close();
    }

    bool ModelStorage::Open(const char* partitionLabel)
    {
        Close();   // Si une partition était déjà ouverte, on la libère d'abord

        // Chercher une partition de type "data", de n'importe quel sous-type, portant ce nom.
        const esp_partition_t* partition = esp_partition_find_first(
            ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, partitionLabel);
        if (partition == nullptr)
        {
            ESP_LOGE(TAG, "Partition '%s' introuvable (voir partitions.csv)", partitionLabel);
            return false;
        }

        // Projeter toute la partition. ESP_PARTITION_MMAP_DATA : accès en lecture de données
        // (par opposition à du code exécutable).
        const void* address = nullptr;
        const esp_err_t result = esp_partition_mmap(
            partition, 0, partition->size, ESP_PARTITION_MMAP_DATA, &address, &handle_);
        if (result != ESP_OK)
        {
            ESP_LOGE(TAG, "Projection de '%s' impossible : %s", partitionLabel, esp_err_to_name(result));
            return false;
        }

        // static_cast : conversion vérifiée par le compilateur (ici void* → uint8_t*).
        data_ = static_cast<const uint8_t*>(address);
        size_ = partition->size;
        mapped_ = true;

        ESP_LOGI(TAG, "Partition '%s' : %u Ko a l'adresse flash 0x%06x, projetee en %p",
                 partitionLabel, static_cast<unsigned>(size_ / 1024),
                 static_cast<unsigned>(partition->address), address);
        return true;
    }

    void ModelStorage::Close()
    {
        if (mapped_)
        {
            esp_partition_munmap(handle_);
            mapped_ = false;
        }

        data_ = nullptr;
        size_ = 0;
    }

} // namespace companion::llm
