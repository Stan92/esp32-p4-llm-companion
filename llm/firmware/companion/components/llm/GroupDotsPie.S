/*
 * ============================================================================
 * GroupDotsPie.S — Sommes de produits d'entiers 8 bits, 16 à la fois
 * ============================================================================
 * Ce fichier est en ASSEMBLEUR : chaque ligne est une instruction du processeur.
 * C'est le seul endroit du projet où l'on descend à ce niveau, parce que le
 * compilateur C++ ne sait pas utiliser seul les instructions vectorielles de
 * l'ESP32-P4 (l'extension « PIE » d'Espressif).
 *
 * Comparaison C# : c'est le rôle de Vector<float> au module 1 (étape 7), sauf
 * qu'ici il faut écrire les instructions à la main. Les registres q0 à q7 font
 * 128 bits : chacun contient 16 entiers de 8 bits.
 *
 * Ce que calcule la fonction, écrit en C++ :
 *
 *     for (g = 0; g < groups; g++) {
 *         int32_t sum = 0;
 *         for (k = 0; k < 16 * vectorsPerGroup; k++)
 *             sum += x[k] * w[k];
 *         sums[g] = sum;
 *         x += 16 * vectorsPerGroup;
 *         w += 16 * vectorsPerGroup;
 *     }
 *
 * Contraintes : x et w doivent être à des adresses multiples de 16 (l'instruction
 * de chargement lit 16 octets alignés). L'appelant le vérifie.
 *
 * Paramètres (convention d'appel RISC-V : les arguments arrivent dans a0, a1, …) :
 *     a0 = x                 entiers de l'entrée
 *     a1 = w                 entiers de la ligne de la matrice
 *     a2 = sums              où écrire une somme (int32) par groupe
 *     a3 = groups            nombre de groupes
 *     a4 = vectorsPerGroup   nombre de blocs de 16 entiers par groupe
 *
 * Registres de travail : t1 et a5. Les instructions PIE n'acceptent qu'une partie des
 * registres (l'assembleur refuse t0 pour lire XACC, par exemple) : d'où a5.
 * ============================================================================
 */

#include "soc/soc_caps.h"

#if SOC_CPU_HAS_PIE

    .text
    .align      4
    .global     companion_llm_group_dots_s8
    .type       companion_llm_group_dots_s8, @function

companion_llm_group_dots_s8:
    blez        a3, .Ldone                  /* aucun groupe : on sort */

.Lgroup:
    esp.zero.xacc                           /* XACC = 0 (l'accumulateur de 40 bits) */
    mv          t1, a4                      /* t1 = blocs restants dans ce groupe */

.Lvector:
    esp.vld.128.ip      q0, a0, 16          /* q0 = 16 entiers de x ; x avance de 16 */
    esp.vld.128.ip      q1, a1, 16          /* q1 = 16 entiers de w ; w avance de 16 */
    esp.vmulas.s8.xacc  q0, q1              /* XACC += somme des 16 produits x[i] * w[i] */
    addi        t1, t1, -1
    bnez        t1, .Lvector                /* bloc suivant du même groupe */

    esp.movx.r.xacc.l   a5                  /* a5 = les 32 bits de poids faible de XACC */
    sw          a5, 0(a2)                   /* sums[g] = a5 */
    addi        a2, a2, 4                   /* case suivante de sums */
    addi        a3, a3, -1
    bnez        a3, .Lgroup                 /* groupe suivant */

.Ldone:
    ret
    .size       companion_llm_group_dots_s8, .-companion_llm_group_dots_s8

#endif /* SOC_CPU_HAS_PIE */
