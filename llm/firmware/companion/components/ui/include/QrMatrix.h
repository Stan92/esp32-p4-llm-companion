// =============================================================================
// QrMatrix.h — Un code QR sous forme de grille de cases
// =============================================================================
// L'écran sait dessiner un code QR lui-même. La page web, elle, doit le dessiner dans
// le navigateur : on lui envoie donc la grille, case par case, et c'est le navigateur
// qui la peint.
// =============================================================================
#pragma once

#include <string>

namespace companion::ui
{
    // Calcule le code QR du texte donné.
    //   size : reçoit le côté du code, en cases (29 pour un texte d'une quarantaine de
    //          caractères) ; 0 si le texte est trop long pour être codé.
    // Rend les cases ligne après ligne, de gauche à droite et de haut en bas, dans une
    // seule chaîne de size × size caractères : « 1 » pour une case noire, « 0 » pour une
    // case blanche. Chaîne vide en cas d'échec.
    std::string QrMatrix(const std::string& text, int& size);
}
