// ============================================================================
// cache_workaround.c — Contournement d'un défaut matériel de l'ESP32-P4
// ============================================================================
// Symptôme : des plantages intermittents « Load access fault » ou « Store access
// fault » à des adresses pourtant valides (RAM interne ou PSRAM), surtout quand
// les deux cœurs travaillent en même temps.
//
// Cause (ticket https://github.com/espressif/esp-idf/issues/19369, encore ouvert
// le 06/12/2026) : au démarrage, ESP-IDF v6.1 règle les mémoires caches du
// processeur sur une stratégie de préchargement dite « arbitraire » (valeur 2).
// D'après les ingénieurs d'Espressif sur ce ticket, cette valeur peut bloquer le
// cache de données de niveau 1 ; l'accès mémoire en cours échoue alors, et le
// processeur le signale comme une « access fault ».
//
// Contournement : remettre ce cache sur la stratégie 0 (« attendre la fin du
// chargement »), très tôt au démarrage. C'est ce fichier.
//
// À SUPPRIMER quand ESP-IDF contiendra le correctif officiel.
//
// Ce fichier est en C : il utilise les en-têtes « hal » d'ESP-IDF, des fonctions
// de bas niveau qui écrivent directement dans les registres du processeur.
// ============================================================================
#include <stdint.h>

#include "hal/cache_ll.h"
#include "hal/cache_types.h"
#include "soc/cache_struct.h"

// __attribute__((constructor)) : le compilateur fait appeler cette fonction
// AVANT app_main, pendant le démarrage du système (≈ un constructeur statique
// en C#). Le nombre (101) fixe l'ordre : les petits numéros passent d'abord,
// et 0 à 100 sont réservés au système.
//
// Le moment compte : l'un des plantages se produisait au lancement de FreeRTOS,
// donc avant app_main. Les constructeurs s'exécutent juste avant.
__attribute__((constructor(101)))
static void companion_cache_workaround(void)
{
    // Niveau 1, cache de DONNÉES seulement : c'est le seul que le ticket met en cause.
    // Le cache d'instructions et le cache de niveau 2 gardent le réglage d'ESP-IDF.
    cache_ll_preload_set_strategy(1, CACHE_TYPE_DATA, CACHE_LL_ID_ALL,
                                  CACHE_LL_PRELOAD_UNTIL_FETCH_DONE);
}

// Relit le réglage dans le registre, pour l'afficher au démarrage : 0 = contournement
// en place, 2 = réglage d'origine d'ESP-IDF.
//
// Cette fonction a un second rôle : comme app_main l'appelle, l'éditeur de liens garde
// ce fichier dans le firmware. Sans aucun appel venant de l'extérieur, il l'écarterait
// comme « inutilisé », et le constructeur ci-dessus ne s'exécuterait jamais.
uint32_t companion_cache_dcache_strategy(void)
{
    return CACHE.l1_dcache_ctrl.l1_dcache_undef_op;
}
