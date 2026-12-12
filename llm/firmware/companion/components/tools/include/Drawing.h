// ============================================================================
// Drawing.h — Un dessin envoyé à la carte, sous forme de traits
// ============================================================================
// La page web ne transmet pas une image mais LES TRAITS du dessin, dans l'ordre où ils
// ont été tracés. C'est bien plus court (quelques centaines d'octets au lieu de dizaines
// de milliers), cela se garde tel quel en mémoire permanente, et la carte peut rejouer le
// dessin trait par trait, comme si quelqu'un dessinait sur son écran.
//
// Le dessin tient dans un carré dont chaque côté est gradué de 0 à 255 : la carte et la
// page le mettent chacune à l'échelle de leur écran.
//
// Le format, un simple texte :
//   - les traits sont séparés par un point ;
//   - un trait commence par un chiffre, sa couleur (0 à 5), suivi de ses points ;
//   - un point occupe quatre caractères : x puis y, chacun sur deux chiffres hexadécimaux.
// Exemple : « 10a0b2040.3ffff » = un trait de couleur 1 passant par (10, 11) puis (32, 64),
// et un point isolé de couleur 3 en (255, 255).
// Ce texte ne contient que des chiffres, des lettres de a à f et des points : il traverse
// un formulaire web sans être transformé.
//
// Fonctions pures, sans matériel : elles s'essaient sur PC (host_test/DrawingTest.cpp).
// ============================================================================
#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

namespace companion::tools {

    constexpr int kDrawingColors = 6;         // les couleurs proposées par la page
    constexpr int kDrawingMaxStrokes = 80;    // au-delà, le dessin est refusé
    constexpr int kDrawingMaxPoints = 600;    // tous traits confondus

    struct DrawingPoint
    {
        uint8_t x = 0;   // 0 à gauche, 255 à droite
        uint8_t y = 0;   // 0 en haut, 255 en bas
    };

    struct DrawingStroke
    {
        int color = 0;                      // 0 à kDrawingColors - 1
        std::vector<DrawingPoint> points;   // au moins un (un seul = un point posé)
    };

    // Lit un dessin. Rend false, et laisse "strokes" vide, si le texte n'a pas exactement
    // la forme attendue ou dépasse les limites : rien n'oblige une requête à venir de
    // notre page, tout est donc vérifié.
    bool DecodeDrawing(std::string_view text, std::vector<DrawingStroke>& strokes);

} // namespace companion::tools
