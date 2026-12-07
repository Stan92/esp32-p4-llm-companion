// ============================================================================
// QrScanner.cpp — Enveloppe de la bibliothèque quirc
// ============================================================================
#include "QrScanner.h"

#include <cstring>   // memcpy

#include "esp_log.h"
#include "quirc.h"

namespace companion::vision {

    namespace {
        const char* TAG = "vision.qr";
    }

    void StretchContrast(uint8_t* gray, size_t count)
    {
        if (gray == nullptr || count == 0)
        {
            return;
        }

        // 1. L'histogramme : combien de points pour chacun des 256 niveaux de gris.
        uint32_t histogram[256] = {};
        for (size_t i = 0; i < count; i++)
        {
            histogram[gray[i]]++;
        }

        // 2. Les bornes : le niveau sous lequel se trouve 1 % des points, et celui
        //    au-dessus duquel se trouve 1 % des points.
        const uint32_t margin = static_cast<uint32_t>(count / 100);
        int low = 0;
        for (uint32_t seen = 0; low < 255; low++)
        {
            seen += histogram[low];
            if (seen > margin)
            {
                break;
            }
        }

        int high = 255;
        for (uint32_t seen = 0; high > 0; high--)
        {
            seen += histogram[high];
            if (seen > margin)
            {
                break;
            }
        }

        // Image presque unie : rien à étirer (on amplifierait seulement le bruit).
        if (high - low < 16)
        {
            return;
        }

        // 3. Une table de correspondance : pour chaque ancien niveau, le nouveau.
        //    La calculer une fois pour 256 valeurs évite une division par point.
        uint8_t table[256];
        for (int level = 0; level < 256; level++)
        {
            int stretched = (level - low) * 255 / (high - low);
            stretched = stretched < 0 ? 0 : (stretched > 255 ? 255 : stretched);
            table[level] = static_cast<uint8_t>(stretched);
        }

        for (size_t i = 0; i < count; i++)
        {
            gray[i] = table[gray[i]];
        }
    }

    // Les deux structures de travail de quirc, regroupées.
    struct QrScanner::Work
    {
        quirc_code code;   // un code repéré : sa position et ses carrés noirs et blancs
        quirc_data data;   // un code décodé : son texte
    };

    QrScanner::QrScanner() = default;

    QrScanner::~QrScanner()
    {
        if (decoder_ != nullptr)
        {
            quirc_destroy(decoder_);
        }
    }

    bool QrScanner::Init(int width, int height)
    {
        if (decoder_ != nullptr)
        {
            return true;
        }

        decoder_ = quirc_new();
        // quirc_resize alloue ses tampons de travail pour cette taille d'image (0 = réussi).
        if (decoder_ == nullptr || quirc_resize(decoder_, width, height) != 0)
        {
            ESP_LOGE(TAG, "Plus de memoire pour le lecteur de codes QR");
            if (decoder_ != nullptr)
            {
                quirc_destroy(decoder_);
                decoder_ = nullptr;
            }

            return false;
        }

        // std::nothrow : renvoie nullptr au lieu de lever une exception si la mémoire manque.
        work_.reset(new (std::nothrow) Work());
        width_ = width;
        height_ = height;
        return work_ != nullptr;
    }

    bool QrScanner::Decode(const uint8_t* gray, std::string& text, int& found)
    {
        found = 0;
        if (decoder_ == nullptr || work_ == nullptr || gray == nullptr)
        {
            return false;
        }

        // quirc_begin rend l'adresse de SON tampon d'image : on y recopie la nôtre.
        // quirc_end lance le repérage des codes.
        uint8_t* buffer = quirc_begin(decoder_, nullptr, nullptr);
        std::memcpy(buffer, gray, static_cast<size_t>(width_) * height_);
        quirc_end(decoder_);

        found = quirc_count(decoder_);
        for (int i = 0; i < found; i++)
        {
            quirc_extract(decoder_, i, &work_->code);
            quirc_decode_error_t error = quirc_decode(&work_->code, &work_->data);
            if (error == QUIRC_ERROR_DATA_ECC)
            {
                // Échec de la correction d'erreurs : le code est peut-être vu en miroir
                // (reflet, écran retourné). On le retourne et on réessaie.
                quirc_flip(&work_->code);
                error = quirc_decode(&work_->code, &work_->data);
            }

            if (error == QUIRC_SUCCESS)
            {
                // payload = les octets du texte ; payload_len = leur nombre.
                text.assign(reinterpret_cast<const char*>(work_->data.payload), static_cast<size_t>(work_->data.payload_len));
                return true;
            }
        }

        return false;
    }

} // namespace companion::vision
