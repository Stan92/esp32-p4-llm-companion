// ============================================================================
// lvgl_memory.c — La mémoire de l'écran, prise en PSRAM
// ============================================================================
// LVGL (la bibliothèque qui dessine l'écran) réserve de la mémoire pour chaque objet
// affiché : un texte, un bouton, une courbe, mais aussi chaque caractère déjà dessiné,
// gardé pour ne pas le redessiner. Ce sont des milliers de petits blocs, qui restent
// réservés tant que l'objet existe ; or un panneau, une fois construit, est gardé caché
// pour se rouvrir vite.
//
// La carte a deux mémoires vives : la mémoire interne (rapide, quelques centaines de Ko,
// la seule où peuvent vivre les piles des tâches, les pilotes et le Wi-Fi) et la PSRAM
// (32 Mo, plus lente). Par défaut un petit bloc est pris en mémoire interne : tous les
// panneaux ouverts une fois, l'écran en occupait une centaine de Ko et n'en laissait
// presque plus aux autres.
//
// LVGL permet de fournir ses propres fonctions de réservation (réglage
// CONFIG_LV_USE_CUSTOM_MALLOC) : ce sont celles de ce fichier, qui prennent tout en PSRAM.
// Si la PSRAM refusait (elle ne devrait pas), on se rabat sur la mémoire ordinaire.
//
// Ce fichier est en C parce que ces fonctions sont appelées par LVGL, écrite en C, sous
// ces noms exacts.
// ============================================================================
#include <stddef.h>

#include "esp_heap_caps.h"   // heap_caps_malloc : réserver dans une mémoire précise
#include "lvgl.h"

// Rien à préparer ni à défaire : la PSRAM est déjà gérée par le système.
void lv_mem_init(void)
{
}

void lv_mem_deinit(void)
{
}

// LVGL sait gérer lui-même des « réservoirs » de mémoire qu'on lui confie. On ne s'en sert
// pas : chaque bloc est demandé au système.
lv_mem_pool_t lv_mem_add_pool(void* mem, size_t bytes)
{
    LV_UNUSED(mem);
    LV_UNUSED(bytes);
    return NULL;
}

void lv_mem_remove_pool(lv_mem_pool_t pool)
{
    LV_UNUSED(pool);
}

// Réserver. MALLOC_CAP_SPIRAM : dans la PSRAM. heap_caps_malloc_prefer essaie les mémoires
// dans l'ordre donné : la PSRAM, puis n'importe laquelle.
void* lv_malloc_core(size_t size)
{
    return heap_caps_malloc_prefer(size, 2, MALLOC_CAP_SPIRAM, MALLOC_CAP_DEFAULT);
}

// Agrandir ou rétrécir un bloc, en gardant son contenu.
void* lv_realloc_core(void* p, size_t new_size)
{
    return heap_caps_realloc_prefer(p, new_size, 2, MALLOC_CAP_SPIRAM, MALLOC_CAP_DEFAULT);
}

// Rendre. Le système retrouve seul de quelle mémoire vient le bloc.
void lv_free_core(void* p)
{
    heap_caps_free(p);
}

// LVGL peut afficher l'état de sa mémoire et la contrôler : non fourni ici (la carte
// suit sa mémoire par ses propres relevés).
void lv_mem_monitor_core(lv_mem_monitor_t* mon_p)
{
    LV_UNUSED(mon_p);
}

lv_result_t lv_mem_test_core(void)
{
    return LV_RESULT_OK;
}
