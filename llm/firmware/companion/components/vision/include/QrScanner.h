// ============================================================================
// QrScanner.h — Cherche et lit un code QR dans une image en niveaux de gris
// ============================================================================
// Le travail est fait par « quirc », une petite bibliothèque C libre, publiée
// par Espressif comme composant. Elle procède en deux temps :
//   1. REPÉRER les codes : elle cherche les trois gros carrés des coins ;
//   2. DÉCODER : elle relit les petits carrés noirs et blancs, corrige les
//      erreurs de lecture (un code QR contient des données de secours) et rend
//      le texte.
//
// Cette classe enveloppe quirc et garde ses tampons de travail d'une image à
// l'autre (≈ une classe C# qui garde un handle natif et implémente Dispose).
// ============================================================================
#pragma once

#include <cstdint>
#include <memory>   // std::unique_ptr
#include <string>

// Déclaration anticipée de la structure interne de quirc : son contenu ne regarde
// que le .cpp.
struct quirc;

namespace companion::vision {

    // Étire le contraste d'une image grise, sur place : le gris le plus sombre devient
    // noir, le plus clair devient blanc, le reste est réparti entre les deux. Une image
    // terne (prise avec peu de lumière) devient lisible à l'œil. Les 1 % de points les
    // plus sombres et les plus clairs sont ignorés pour ne pas dépendre d'un reflet.
    void StretchContrast(uint8_t* gray, size_t count);

    class QrScanner
    {
    public:
        QrScanner();
        ~QrScanner();   // rend la mémoire de quirc

        // Prépare les tampons pour des images de cette taille. À appeler une fois.
        bool Init(int width, int height);

        // Cherche un code QR dans l'image. Renvoie true et remplit "text" si un code a été
        // lu sans erreur. "found" reçoit le nombre de codes REPÉRÉS, lus ou non : un code
        // repéré mais illisible (flou, trop loin) donne found = 1 et false.
        bool Decode(const uint8_t* gray, std::string& text, int& found);

    private:
        quirc* decoder_ = nullptr;
        int width_ = 0;
        int height_ = 0;

        // Deux grosses structures de quirc (plusieurs Ko chacune) : sur le tas, pas sur la
        // pile de la tâche. Le type exact n'est connu que dans le .cpp, d'où "Work".
        struct Work;
        std::unique_ptr<Work> work_;
    };

} // namespace companion::vision
