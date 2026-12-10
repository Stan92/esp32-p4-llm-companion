// ============================================================================
// AlarmTest.cpp — Essai sur PC du réveil
// ============================================================================
// AlarmClock n'a besoin d'aucun matériel : on lui donne des heures, il dit quand
// sonner. Ce programme lui rejoue des matinées inventées et vérifie ses réponses.
//
// Compilation et lancement (g++ sous Linux ou WSL, depuis ce dossier) :
//
//   g++ -std=c++20 -Wall -Wextra -I../include AlarmTest.cpp ../AlarmClock.cpp -o alarm_test
//   ./alarm_test
//
// Le programme écrit une ligne par vérification et rend 0 si tout est juste.
// ============================================================================
#include <cstdint>
#include <cstdio>

#include "AlarmClock.h"

using companion::tools::AlarmClock;
using companion::tools::AlarmEvent;
using companion::tools::AlarmSettings;

static int echecs = 0;

static void Verifier(bool condition, const char* quoi)
{
    printf("%s  %s\n", condition ? "ok   " : "ECHEC", quoi);
    if (!condition)
    {
        echecs++;
    }
}

// Le jeudi 10 décembre 2026 est le jour numéro 20 797 depuis le 1er janvier 1970.
static constexpr int64_t kJeudi = 20797;

// Une heure locale : jour, heure, minute, seconde.
static int64_t Heure(int64_t jour, int h, int m, int s = 0)
{
    return jour * 86400 + h * 3600 + m * 60 + s;
}

// Fait passer le temps seconde par seconde, de "debut" à "fin" compris, et compte les
// sonneries ; "premiere" reçoit l'heure de la première.
static int Derouler(AlarmClock& reveil, int64_t debut, int64_t fin, int64_t* premiere = nullptr)
{
    int sonneries = 0;
    for (int64_t t = debut; t <= fin; t++)
    {
        if (reveil.Update(t) == AlarmEvent::Ring)
        {
            if (sonneries == 0 && premiere != nullptr)
            {
                *premiere = t;
            }

            sonneries++;
        }
    }

    return sonneries;
}

int main()
{
    AlarmSettings semaine;   // 7 h, du lundi au vendredi
    semaine.enabled = true;

    Verifier(AlarmClock::Weekday(Heure(kJeudi, 12, 0)) == 3, "le 10 decembre 2026 est un jeudi");
    Verifier(AlarmClock::Weekday(0) == 3, "le 1er janvier 1970 est un jeudi");
    Verifier(AlarmClock::Weekday(Heure(kJeudi + 3, 0, 0)) == 6, "trois jours plus tard, un dimanche");

    {
        AlarmClock reveil;
        reveil.Set(semaine);
        int64_t premiere = 0;
        const int sonneries = Derouler(reveil, Heure(kJeudi, 6, 59), Heure(kJeudi, 7, 1), &premiere);
        Verifier(sonneries == 1 && premiere == Heure(kJeudi, 7, 0), "sonne une fois, a 7 h pile");
        Verifier(reveil.Ringing(), "il sonne encore une minute apres");
    }

    {
        AlarmClock reveil;
        reveil.Set(semaine);
        Verifier(Derouler(reveil, Heure(kJeudi + 2, 6, 59), Heure(kJeudi + 2, 7, 5)) == 0, "ne sonne pas le samedi");
    }

    {
        AlarmClock reveil;
        AlarmSettings coupe = semaine;
        coupe.enabled = false;
        reveil.Set(coupe);
        Verifier(Derouler(reveil, Heure(kJeudi, 6, 59), Heure(kJeudi, 7, 5)) == 0, "ne sonne pas s'il est coupe");
    }

    {
        // La carte démarre à 7 h 30 : le réveil de 7 h est perdu, pas joué en retard.
        AlarmClock reveil;
        reveil.Set(semaine);
        Verifier(Derouler(reveil, Heure(kJeudi, 7, 30), Heure(kJeudi, 7, 40)) == 0, "demarrage apres l'heure : rien");
    }

    {
        // L'heure arrive par le réseau : l'horloge saute de 1970 à 7 h 30.
        AlarmClock reveil;
        reveil.Set(semaine);
        reveil.Update(120);
        Verifier(reveil.Update(Heure(kJeudi, 7, 30)) == AlarmEvent::None, "saut d'horloge par-dessus l'heure : rien");
    }

    {
        // Une tâche occupée saute quelques secondes : le réveil sonne quand même.
        AlarmClock reveil;
        reveil.Set(semaine);
        reveil.Update(Heure(kJeudi, 6, 59, 58));
        Verifier(reveil.Update(Heure(kJeudi, 7, 0, 4)) == AlarmEvent::Ring, "quelques secondes sautees : sonne");
    }

    {
        // Arrêter : silence jusqu'au lendemain.
        AlarmClock reveil;
        reveil.Set(semaine);
        Derouler(reveil, Heure(kJeudi, 6, 59), Heure(kJeudi, 7, 0, 10));
        reveil.Stop();
        Verifier(!reveil.Ringing(), "Arreter fait taire");
        Verifier(Derouler(reveil, Heure(kJeudi, 7, 0, 11), Heure(kJeudi, 23, 59)) == 0, "plus rien le meme jour");
        int64_t premiere = 0;
        Verifier(Derouler(reveil, Heure(kJeudi + 1, 0, 0), Heure(kJeudi + 1, 7, 1), &premiere) == 1 &&
                 premiere == Heure(kJeudi + 1, 7, 0), "resonne le lendemain a 7 h");
    }

    {
        // Reporter : nouvelle sonnerie dix minutes plus tard, et encore une fois.
        AlarmClock reveil;
        reveil.Set(semaine);
        Derouler(reveil, Heure(kJeudi, 6, 59), Heure(kJeudi, 7, 0, 20));
        reveil.Snooze(Heure(kJeudi, 7, 0, 20));
        Verifier(!reveil.Ringing(), "Reporter fait taire");
        int64_t suivante = 0;
        Verifier(reveil.Next(Heure(kJeudi, 7, 0, 21), suivante) && suivante == Heure(kJeudi, 7, 10, 20),
                 "la prochaine sonnerie est celle du report");
        int64_t premiere = 0;
        Verifier(Derouler(reveil, Heure(kJeudi, 7, 0, 21), Heure(kJeudi, 7, 11), &premiere) == 1 &&
                 premiere == Heure(kJeudi, 7, 10, 20), "resonne dix minutes apres le report");
        reveil.Snooze(Heure(kJeudi, 7, 11));
        Verifier(Derouler(reveil, Heure(kJeudi, 7, 11, 1), Heure(kJeudi, 7, 22)) == 1, "un second report sonne aussi");
    }

    {
        // Personne ne répond : la sonnerie s'arrête seule après cinq minutes.
        AlarmClock reveil;
        reveil.Set(semaine);
        Derouler(reveil, Heure(kJeudi, 6, 59), Heure(kJeudi, 7, 4, 59));
        Verifier(reveil.Ringing(), "sonne encore apres 4 min 59");
        Verifier(reveil.Update(Heure(kJeudi, 7, 5)) == AlarmEvent::Timeout && !reveil.Ringing(), "s'arrete seule a 5 min");
    }

    {
        // Changer le réglage pendant la sonnerie la fait taire.
        AlarmClock reveil;
        reveil.Set(semaine);
        Derouler(reveil, Heure(kJeudi, 6, 59), Heure(kJeudi, 7, 0, 5));
        reveil.Set(semaine);
        Verifier(!reveil.Ringing(), "un nouveau reglage fait taire");
    }

    {
        // La prochaine sonnerie, pour l'afficher.
        AlarmClock reveil;
        reveil.Set(semaine);
        int64_t suivante = 0;
        Verifier(reveil.Next(Heure(kJeudi, 6, 0), suivante) && suivante == Heure(kJeudi, 7, 0), "prochaine : aujourd'hui a 7 h");
        Verifier(reveil.Next(Heure(kJeudi, 8, 0), suivante) && suivante == Heure(kJeudi + 1, 7, 0), "prochaine : demain vendredi");
        Verifier(reveil.Next(Heure(kJeudi + 1, 8, 0), suivante) && suivante == Heure(kJeudi + 4, 7, 0),
                 "vendredi apres l'heure : lundi");

        AlarmSettings aucun = semaine;
        aucun.days = 0;
        reveil.Set(aucun);
        Verifier(!reveil.Next(Heure(kJeudi, 6, 0), suivante), "aucun jour coche : pas de prochaine sonnerie");
        Verifier(Derouler(reveil, Heure(kJeudi, 6, 59), Heure(kJeudi, 7, 1)) == 0, "aucun jour coche : ne sonne pas");

        AlarmSettings jeudi = semaine;
        jeudi.days = 1 << 3;   // le jeudi seulement
        reveil.Set(jeudi);
        Verifier(reveil.Next(Heure(kJeudi, 8, 0), suivante) && suivante == Heure(kJeudi + 7, 7, 0),
                 "un seul jour, heure passee : dans une semaine");
    }

    {
        // Des valeurs hors bornes sont ramenées dans les bornes.
        AlarmClock reveil;
        AlarmSettings fou;
        fou.hour = 31;
        fou.minute = -4;
        fou.days = 0xFF;
        reveil.Set(fou);
        Verifier(reveil.Settings().hour == 23 && reveil.Settings().minute == 0 && reveil.Settings().days == 0x7F,
                 "heure, minute et jours ramenes dans leurs bornes");
    }

    printf("%s : %d echec(s)\n", echecs == 0 ? "TOUT EST JUSTE" : "IL Y A DES ERREURS", echecs);
    return echecs == 0 ? 0 : 1;
}
