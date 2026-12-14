// ============================================================================
// NightRangeTest.cpp — Essai sur PC de la plage de nuit
// ============================================================================
// Compilation et lancement (g++ sous Linux ou WSL, depuis ce dossier) :
//
//   g++ -std=c++20 -Wall -Wextra -I../include NightRangeTest.cpp -o night_test
//   ./night_test
//
// Le programme écrit une ligne par vérification et rend 0 si tout est juste.
// ============================================================================
#include <cstdio>

#include "NightRange.h"

using companion::tools::InNightRange;

static int echecs = 0;

static void Verifier(bool condition, const char* quoi)
{
    printf("%s  %s\n", condition ? "ok   " : "ECHEC", quoi);
    if (!condition)
    {
        echecs++;
    }
}

// « 23:00 » s'écrit Minute(23, 0).
static constexpr int Minute(int heure, int minute)
{
    return heure * 60 + minute;
}

int main()
{
    // Une plage qui enjambe minuit : de 23:00 à 07:00.
    const int soir = Minute(23, 0);
    const int matin = Minute(7, 0);
    Verifier(!InNightRange(Minute(22, 59), soir, matin), "23:00-07:00, a 22:59 : jour");
    Verifier(InNightRange(Minute(23, 0), soir, matin), "23:00-07:00, a 23:00 : nuit (le debut compte)");
    Verifier(InNightRange(Minute(23, 59), soir, matin), "23:00-07:00, a 23:59 : nuit");
    Verifier(InNightRange(Minute(0, 0), soir, matin), "23:00-07:00, a 00:00 : nuit");
    Verifier(InNightRange(Minute(3, 30), soir, matin), "23:00-07:00, a 03:30 : nuit");
    Verifier(InNightRange(Minute(6, 59), soir, matin), "23:00-07:00, a 06:59 : nuit");
    Verifier(!InNightRange(Minute(7, 0), soir, matin), "23:00-07:00, a 07:00 : jour (la fin ne compte pas)");
    Verifier(!InNightRange(Minute(12, 0), soir, matin), "23:00-07:00, a 12:00 : jour");

    // Une plage dans la même journée : de 01:00 à 06:00.
    Verifier(!InNightRange(Minute(0, 59), Minute(1, 0), Minute(6, 0)), "01:00-06:00, a 00:59 : jour");
    Verifier(InNightRange(Minute(1, 0), Minute(1, 0), Minute(6, 0)), "01:00-06:00, a 01:00 : nuit");
    Verifier(InNightRange(Minute(5, 59), Minute(1, 0), Minute(6, 0)), "01:00-06:00, a 05:59 : nuit");
    Verifier(!InNightRange(Minute(6, 0), Minute(1, 0), Minute(6, 0)), "01:00-06:00, a 06:00 : jour");
    Verifier(!InNightRange(Minute(23, 0), Minute(1, 0), Minute(6, 0)), "01:00-06:00, a 23:00 : jour");

    // Début et fin égaux : jamais nuit.
    Verifier(!InNightRange(Minute(8, 0), Minute(8, 0), Minute(8, 0)), "08:00-08:00, a 08:00 : jour");
    Verifier(!InNightRange(Minute(3, 0), Minute(8, 0), Minute(8, 0)), "08:00-08:00, a 03:00 : jour");

    // Les bornes de la journée.
    Verifier(InNightRange(0, Minute(23, 59), 1), "23:59-00:01, a 00:00 : nuit");
    Verifier(InNightRange(Minute(23, 59), Minute(23, 59), 1), "23:59-00:01, a 23:59 : nuit");
    Verifier(!InNightRange(1, Minute(23, 59), 1), "23:59-00:01, a 00:01 : jour");

    printf("\n%s\n", echecs == 0 ? "Tout est juste." : "DES VERIFICATIONS ONT ECHOUE.");
    return echecs == 0 ? 0 : 1;
}
