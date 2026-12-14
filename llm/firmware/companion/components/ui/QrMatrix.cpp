// =============================================================================
// QrMatrix.cpp — Un code QR sous forme de grille de cases
// =============================================================================
#include "QrMatrix.h"

#include <cstdint>
#include <vector>

// Le calcul du code QR est celui que LVGL utilise pour l'écran : une petite bibliothèque
// en C, rangée dans ses sources. extern "C" : ses fonctions gardent leur nom du C.
extern "C" {
#include "libs/qrcode/qrcodegen.h"
}

namespace companion::ui
{
    namespace {
        // La « version » d'un code QR fixe sa taille : la version 10 fait 57 cases de côté
        // et contient plus de 200 caractères, bien plus qu'il n'en faut ici.
        constexpr int kMaxVersion = 10;
    }

    std::string QrMatrix(const std::string& text, int& size)
    {
        size = 0;

        // Deux tampons de travail, à la taille que la bibliothèque demande pour cette version.
        std::vector<uint8_t> code(qrcodegen_BUFFER_LEN_FOR_VERSION(kMaxVersion));
        std::vector<uint8_t> work(qrcodegen_BUFFER_LEN_FOR_VERSION(kMaxVersion));

        // Correction d'erreurs « moyenne » : le code reste lisible avec un reflet ou une
        // case mal rendue. La bibliothèque choisit elle-même la plus petite version.
        if (!qrcodegen_encodeText(text.c_str(), work.data(), code.data(), qrcodegen_Ecc_MEDIUM,
                                  qrcodegen_VERSION_MIN, kMaxVersion, qrcodegen_Mask_AUTO, true))
        {
            return "";
        }

        size = qrcodegen_getSize(code.data());
        std::string cells;
        cells.reserve(static_cast<size_t>(size) * static_cast<size_t>(size));
        for (int y = 0; y < size; y++)
        {
            for (int x = 0; x < size; x++)
            {
                cells += qrcodegen_getModule(code.data(), x, y) ? '1' : '0';
            }
        }

        return cells;
    }
}
