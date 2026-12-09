// ============================================================================
// PartitionStorage.cpp — Une partition de la flash, pour le journal des mesures
// ============================================================================
#include "PartitionStorage.h"

#include "esp_log.h"

namespace companion::sensors {

    static const char* TAG = "historique";

    const esp_partition_t* PartitionStorage::Partition() const
    {
        if (!searched_)
        {
            searched_ = true;

            // Type « data », n'importe quel sous-type, le nom donné au constructeur.
            partition_ = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, label_);
            if (partition_ == nullptr)
            {
                ESP_LOGW(TAG, "Partition \"%s\" introuvable", label_);
            }
        }
        return partition_;
    }

    size_t PartitionStorage::Size() const
    {
        const esp_partition_t* partition = Partition();
        return partition != nullptr ? partition->size : 0;
    }

    bool PartitionStorage::Read(size_t offset, void* destination, size_t length)
    {
        const esp_partition_t* partition = Partition();
        return partition != nullptr && esp_partition_read(partition, offset, destination, length) == ESP_OK;
    }

    bool PartitionStorage::Write(size_t offset, const void* source, size_t length)
    {
        const esp_partition_t* partition = Partition();
        return partition != nullptr && esp_partition_write(partition, offset, source, length) == ESP_OK;
    }

    bool PartitionStorage::Erase(size_t offset, size_t length)
    {
        const esp_partition_t* partition = Partition();
        return partition != nullptr && esp_partition_erase_range(partition, offset, length) == ESP_OK;
    }

} // namespace companion::sensors
