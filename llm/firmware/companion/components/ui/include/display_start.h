// display_start.h — Déclaration de la fonction C qui démarre l'écran (voir display_start.c).

#pragma once

#include "lvgl.h"

// extern "C" : quand ce fichier est inclus depuis du C++, indique que la fonction
// est compilée en C (son nom n'est pas transformé par le compilateur C++).
#ifdef __cplusplus
extern "C" {
#endif

// Démarre l'écran, le tactile et la tâche de LVGL. Renvoie NULL en cas d'échec.
// Le rétroéclairage reste éteint : voir bsp_display_brightness_set.
lv_display_t *companion_display_start(void);

// Retourne l'image et le tactile de 180 degrés (true), ou les remet dans le sens d'origine
// (false). À appeler verrou de LVGL pris ; ce qui est déjà à l'écran n'est pas redessiné.
bool companion_display_set_flipped(bool flipped);

#ifdef __cplusplus
}
#endif
