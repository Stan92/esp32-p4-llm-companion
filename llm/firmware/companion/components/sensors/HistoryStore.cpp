// ============================================================================
// HistoryStore.cpp — Le journal des mesures, gardé en mémoire flash
// ============================================================================
#include "HistoryStore.h"

#include <algorithm>   // std::min
#include <cstring>     // memcmp

namespace companion::sensors {

    // Fonctions et constantes internes à ce fichier (≈ membres « private static » en C#).
    namespace {

        // La signature d'un en-tête de secteur : les lettres « HIS », puis le numéro
        // du format des cases (il change chaque fois qu'on ajoute un champ).
        constexpr uint8_t kMagic[4] = {'H', 'I', 'S', '2'};

        // Les octets d'une case couverts par la somme de contrôle : tous sauf les deux
        // derniers, qui la contiennent.
        constexpr int kCheckedBytes = static_cast<int>(HistoryStore::kRecordSize) - 2;

        // Écrit un entier de 16 ou 32 bits octet par octet, poids faible en premier.
        // On le fait à la main plutôt que de recopier la structure telle quelle : le
        // format du journal ne dépend ainsi ni du compilateur ni du processeur.
        void Put16(uint8_t* bytes, uint16_t value)
        {
            bytes[0] = static_cast<uint8_t>(value & 0xFF);
            bytes[1] = static_cast<uint8_t>(value >> 8);
        }

        void Put32(uint8_t* bytes, uint32_t value)
        {
            Put16(bytes, static_cast<uint16_t>(value & 0xFFFF));
            Put16(bytes + 2, static_cast<uint16_t>(value >> 16));
        }

        uint16_t Get16(const uint8_t* bytes)
        {
            return static_cast<uint16_t>(bytes[0] | (bytes[1] << 8));
        }

        uint32_t Get32(const uint8_t* bytes)
        {
            return static_cast<uint32_t>(Get16(bytes)) | (static_cast<uint32_t>(Get16(bytes + 2)) << 16);
        }

        // La somme de contrôle d'une mesure : la somme de ses douze premiers octets,
        // chacun multiplié par son rang (un octet déplacé change donc le résultat),
        // plus une constante. Elle sert à reconnaître une case à moitié écrite.
        uint16_t Checksum(const uint8_t* record)
        {
            uint32_t sum = 0x5A5A;
            for (int i = 0; i < kCheckedBytes; i++)
            {
                sum += static_cast<uint32_t>(record[i]) * static_cast<uint32_t>(i + 1);
            }
            return static_cast<uint16_t>(sum & 0xFFFF);
        }

        // Une case jamais écrite depuis l'effacement de son secteur : tous ses octets à 0xFF.
        bool IsBlank(const uint8_t* record)
        {
            for (size_t i = 0; i < HistoryStore::kRecordSize; i++)
            {
                if (record[i] != 0xFF)
                {
                    return false;
                }
            }
            return true;
        }

        void Encode(const HistorySample& sample, uint8_t* record)
        {
            Put32(record, sample.epochSeconds);
            Put16(record + 4, static_cast<uint16_t>(sample.temperatureTenths));
            Put16(record + 6, static_cast<uint16_t>(sample.humidity));
            Put16(record + 8, static_cast<uint16_t>(sample.gasHundredOhms));
            Put16(record + 10, sample.pressureTenths);
            Put16(record + kCheckedBytes, Checksum(record));
        }

        // false : la case est vierge ou abîmée.
        bool Decode(const uint8_t* record, HistorySample& sample)
        {
            if (IsBlank(record) || Get16(record + kCheckedBytes) != Checksum(record))
            {
                return false;
            }

            sample.epochSeconds = Get32(record);
            sample.temperatureTenths = static_cast<int16_t>(Get16(record + 4));
            sample.humidity = static_cast<int16_t>(Get16(record + 6));
            sample.gasHundredOhms = static_cast<int16_t>(Get16(record + 8));
            sample.pressureTenths = Get16(record + 10);
            return true;
        }

    } // namespace

    bool HistoryStore::ReadHeader(int sector, uint32_t& sequence)
    {
        uint8_t header[kHeaderSize];
        if (!storage_.Read(static_cast<size_t>(sector) * kSectorSize, header, sizeof(header)))
        {
            return false;
        }

        // memcmp compare deux zones de mémoire ; 0 = identiques.
        if (memcmp(header, kMagic, sizeof(kMagic)) != 0)
        {
            return false;
        }

        sequence = Get32(header + 4);
        return true;
    }

    bool HistoryStore::StartSector(int sector, uint32_t sequence)
    {
        const size_t offset = static_cast<size_t>(sector) * kSectorSize;
        if (!storage_.Erase(offset, kSectorSize))
        {
            return false;
        }

        uint8_t header[kHeaderSize];
        memcpy(header, kMagic, sizeof(kMagic));
        Put32(header + 4, sequence);
        if (!storage_.Write(offset, header, sizeof(header)))
        {
            return false;
        }

        current_ = sector;
        sequence_ = sequence;
        nextSlot_ = 0;
        return true;
    }

    bool HistoryStore::Open()
    {
        open_ = false;
        sectorCount_ = static_cast<int>(storage_.Size() / kSectorSize);
        if (sectorCount_ < 2)
        {
            // Avec un seul secteur, l'effacer pour continuer ferait tout perdre d'un coup.
            return false;
        }

        // 1. Le secteur courant est celui qui porte le plus grand numéro d'ordre.
        int newest = -1;
        uint32_t newestSequence = 0;
        for (int sector = 0; sector < sectorCount_; sector++)
        {
            uint32_t sequence = 0;
            if (ReadHeader(sector, sequence) && (newest < 0 || sequence > newestSequence))
            {
                newest = sector;
                newestSequence = sequence;
            }
        }

        // 2. Aucun en-tête : la zone est vierge (première mise en route). On commence
        //    le journal au secteur 0.
        if (newest < 0)
        {
            open_ = StartSector(0, 1);
            return open_;
        }

        current_ = newest;
        sequence_ = newestSequence;

        // 3. La prochaine case libre suit la DERNIÈRE case écrite. On cherche depuis la
        //    fin : une case abîmée au milieu (coupure de courant) ne doit pas être prise
        //    pour la fin du journal, car on ne peut pas réécrire sur une case déjà écrite.
        nextSlot_ = 0;
        for (int slot = kRecordsPerSector - 1; slot >= 0; slot--)
        {
            uint8_t record[kRecordSize];
            if (!storage_.Read(SlotOffset(current_, slot), record, sizeof(record)))
            {
                return false;
            }

            if (!IsBlank(record))
            {
                nextSlot_ = slot + 1;
                break;
            }
        }

        open_ = true;
        return true;
    }

    bool HistoryStore::Append(const HistorySample& sample)
    {
        if (!open_)
        {
            return false;
        }

        // Secteur plein : on passe au suivant, en revenant au premier après le dernier.
        // C'est là que les mesures les plus anciennes sont effacées.
        if (nextSlot_ >= kRecordsPerSector)
        {
            if (!StartSector((current_ + 1) % sectorCount_, sequence_ + 1))
            {
                return false;
            }
        }

        uint8_t record[kRecordSize];
        Encode(sample, record);
        const bool written = storage_.Write(SlotOffset(current_, nextSlot_), record, sizeof(record));

        // La case est considérée comme utilisée même en cas d'échec : elle a pu être
        // écrite en partie, et on ne réécrit jamais sur une case entamée.
        nextSlot_++;
        return written;
    }

    int HistoryStore::ReadLast(std::span<HistorySample> destination)
    {
        if (!open_ || destination.empty())
        {
            return 0;
        }

        // On remonte le temps : du secteur courant vers les précédents, et dans chaque
        // secteur de la dernière case vers la première. Les mesures sont rangées à
        // partir de la FIN du tableau ; on les ramènera au début une fois le compte connu.
        const int capacity = static_cast<int>(destination.size());
        int found = 0;
        int sector = current_;
        uint32_t sequence = sequence_;
        int lastSlot = nextSlot_ - 1;

        for (int visited = 0; visited < sectorCount_ && found < capacity; visited++)
        {
            for (int slot = lastSlot; slot >= 0 && found < capacity; slot--)
            {
                uint8_t record[kRecordSize];
                HistorySample sample;
                if (storage_.Read(SlotOffset(sector, slot), record, sizeof(record)) && Decode(record, sample))
                {
                    found++;
                    destination[static_cast<size_t>(capacity - found)] = sample;
                }
            }

            // Le secteur précédent ne compte que s'il porte le numéro d'ordre juste
            // avant : sinon il est vierge, ou il a déjà été réutilisé.
            sector = (sector + sectorCount_ - 1) % sectorCount_;
            uint32_t previousSequence = 0;
            if (!ReadHeader(sector, previousSequence) || previousSequence + 1 != sequence)
            {
                break;
            }

            sequence = previousSequence;
            lastSlot = kRecordsPerSector - 1;
        }

        // Ramène les mesures trouvées au début du tableau, sans changer leur ordre.
        if (found < capacity)
        {
            for (int i = 0; i < found; i++)
            {
                destination[static_cast<size_t>(i)] = destination[static_cast<size_t>(capacity - found + i)];
            }
        }

        return found;
    }

} // namespace companion::sensors
