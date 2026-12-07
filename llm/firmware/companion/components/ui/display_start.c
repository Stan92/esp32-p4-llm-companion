// ============================================================================
// display_start.c — Démarrage de l'écran avec nos réglages
// ============================================================================
// Ce fichier est en C (pas en C++) : la macro ESP_LV_ADAPTER_DEFAULT_CONFIG du
// pilote remplit une structure avec une syntaxe que le C++ n'accepte pas.
// Il n'expose qu'une fonction, appelée par CompanionScreen.cpp.
// ============================================================================

#include "bsp/esp-bsp.h"
#include "display_start.h"

lv_display_t *companion_display_start(void)
{
    bsp_display_cfg_t cfg = {
        .lv_adapter_cfg = ESP_LV_ADAPTER_DEFAULT_CONFIG(),
        .rotation = ESP_LV_ADAPTER_ROTATE_0,                 // portrait : 320 de large, 480 de haut
        .tear_avoid_mode = ESP_LV_ADAPTER_TEAR_AVOID_MODE_NONE,
    };

    // La tâche de LVGL, créée par le pilote :
    //  - sur le cœur 0 (le LLM calcule sur le cœur 1) ;
    //  - priorité 6, au-dessus du LLM (5) : l'écran passe d'abord, il reste fluide ;
    //  - 32 Ko de pile au lieu de 8 : FreeType dessine les caractères dans cette tâche
    //    et consomme beaucoup de pile.
    //
    // ATTENTION : avec l'écran, le calcul sur deux cœurs (ParallelRunner) fait planter la
    // carte par intermittence, que cette tâche soit sur le cœur 0 ou sur le cœur 1
    // (mesuré le 06/12/2026, cause non identifiée). Voir kDeuxCoeurs dans main.cpp.
    cfg.lv_adapter_cfg.task_core_id = 0;
    cfg.lv_adapter_cfg.task_priority = 6;
    cfg.lv_adapter_cfg.task_stack_size = 32 * 1024;

    return bsp_display_start_with_config(&cfg);
}
