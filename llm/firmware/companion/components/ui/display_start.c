// ============================================================================
// display_start.c — Démarrage de l'écran avec nos réglages, et sens de l'écran
// ============================================================================
// Ce fichier est en C (pas en C++) : les macros ESP_LV_ADAPTER_…_CONFIG du
// pilote remplissent une structure avec une syntaxe que le C++ n'accepte pas.
// Il n'expose que deux fonctions, appelées par CompanionScreen.cpp.
//
// Le pilote de la carte sait démarrer l'écran en un appel, mais il garde alors
// pour lui la « poignée » de la dalle (≈ une référence d'objet en C#). Or c'est
// elle qu'il faut pour retourner l'image. On refait donc ici, une à une, les
// mêmes étapes que lui, en gardant les deux poignées : la dalle et le tactile.
// ============================================================================

#include "bsp/esp-bsp.h"
#include "bsp/display.h"
#include "bsp/touch.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_touch.h"
#include "esp_lv_adapter.h"
#include "display_start.h"

static esp_lcd_panel_handle_t s_panel = NULL;   // la dalle
static esp_lcd_touch_handle_t s_touch = NULL;   // le tactile

lv_display_t *companion_display_start(void)
{
    // La tâche de LVGL, créée par le pilote :
    //  - sur le cœur 0 (le LLM calcule sur le cœur 1) ;
    //  - priorité 6, au-dessus du LLM (5) : l'écran passe d'abord, il reste fluide ;
    //  - 32 Ko de pile au lieu de 8 : FreeType dessine les caractères dans cette tâche
    //    et consomme beaucoup de pile.
    esp_lv_adapter_config_t adapter = ESP_LV_ADAPTER_DEFAULT_CONFIG();
    adapter.task_core_id = 0;
    adapter.task_priority = 6;
    adapter.task_stack_size = 32 * 1024;
    if (esp_lv_adapter_init(&adapter) != ESP_OK || bsp_display_brightness_init() != ESP_OK)
    {
        return NULL;
    }

    // La dalle : le pilote de la carte règle le bus, la puce ST7796 et le sens d'origine.
    bsp_lcd_handles_t handles;
    if (bsp_display_new_with_handles(NULL, &handles) != ESP_OK)
    {
        return NULL;
    }

    s_panel = handles.panel;

    // L'écran vu par LVGL : portrait, 320 de large et 480 de haut, dessiné par bandes de
    // 50 lignes. La rotation reste à zéro ici : pour ce type de dalle, la bibliothèque ne
    // sait pas retourner l'image, c'est la dalle elle-même qui le fait (voir plus bas).
    const esp_lv_adapter_display_config_t display_config = {
        .panel = handles.panel,
        .panel_io = handles.io,
        .profile = {
            .interface = ESP_LV_ADAPTER_PANEL_IF_OTHER,
            .rotation = ESP_LV_ADAPTER_ROTATE_0,
            .hor_res = BSP_LCD_H_RES,
            .ver_res = BSP_LCD_V_RES,
            .buffer_height = 50,
            .use_psram = false,
            .enable_ppa_accel = false,
            .require_double_buffer = false,
        },
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
    };
    lv_display_t *display = esp_lv_adapter_register_display(&display_config);
    if (display == NULL)
    {
        return NULL;
    }

    // Le tactile, dans le sens d'origine.
    const bsp_touch_config_t touch_config = { 0 };
    if (bsp_touch_new(&touch_config, &s_touch) != ESP_OK || s_touch == NULL)
    {
        return NULL;
    }

    const esp_lv_adapter_touch_config_t touch = ESP_LV_ADAPTER_TOUCH_DEFAULT_CONFIG(display, s_touch);
    if (esp_lv_adapter_register_touch(&touch) == NULL || esp_lv_adapter_start() != ESP_OK)
    {
        return NULL;
    }

    return display;
}

bool companion_display_set_flipped(bool flipped)
{
    if (s_panel == NULL || s_touch == NULL)
    {
        return false;
    }

    // La dalle sait d'elle-même inverser le sens dans lequel elle range les points, de
    // gauche à droite et de haut en bas : c'est un réglage de la puce, sans aucun calcul
    // pour le processeur. Sens d'origine de cette carte : miroir horizontal seul. Tête en
    // bas = l'inverse des deux, miroir vertical seul.
    bool ok = esp_lcd_panel_mirror(s_panel, !flipped, flipped) == ESP_OK;

    // Le tactile, lui, ne tourne pas avec l'image : on lui demande d'inverser les deux
    // coordonnées du doigt pour qu'elles retombent sur ce qui est dessiné.
    ok = esp_lcd_touch_set_mirror_x(s_touch, flipped) == ESP_OK && ok;
    ok = esp_lcd_touch_set_mirror_y(s_touch, flipped) == ESP_OK && ok;
    return ok;
}
