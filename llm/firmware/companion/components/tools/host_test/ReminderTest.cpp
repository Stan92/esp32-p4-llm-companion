// ============================================================================
// ReminderTest.cpp — Essai sur PC des rappels à heure fixe
// ============================================================================
// Compilation et lancement (g++ sous Linux ou WSL, depuis ce dossier) :
//
//   g++ -std=c++20 -Wall -Wextra -I../include ReminderTest.cpp -o reminder_test
//   ./reminder_test
//
// Le programme écrit une ligne par vérification et rend 0 si tout est juste.
// ============================================================================
#include <cstdio>

#include "ReminderList.h"

using companion::tools::Reminder;
using companion::tools::ReminderList;

static int echecs = 0;

static void Verifier(bool condition, const char* quoi)
{
    printf("%s  %s\n", condition ? "ok   " : "ECHEC", quoi);
    if (!condition)
    {
        echecs++;
    }
}

// Le lundi 14 décembre 2026 est le jour 20 801 depuis 1970 (vérifié plus bas par Weekday).
static constexpr int64_t kLundi = 20801;

static constexpr int64_t Instant(int64_t jour, int heure, int minute, int seconde = 0)
{
    return jour * 86400 + heure * 3600 + minute * 60 + seconde;
}

static Reminder Rappel(int heure, int minute, const char* texte, uint8_t jours = 0b1111111)
{
    Reminder rappel;
    rappel.enabled = true;
    rappel.hour = heure;
    rappel.minute = minute;
    rappel.days = jours;
    rappel.text = texte;
    return rappel;
}

int main()
{
    Verifier(ReminderList::Weekday(Instant(kLundi, 12, 0)) == 0, "le 14 decembre 2026 est un lundi");
    Verifier(ReminderList::Weekday(Instant(kLundi + 6, 0, 0)) == 6, "six jours plus tard : dimanche");
    Verifier(ReminderList::Weekday(0) == 3, "le 1er janvier 1970 etait un jeudi");

    {
        ReminderList liste;
        liste.Set(0, Rappel(8, 0, "Medicament"));
        Verifier(liste.Update(Instant(kLundi, 7, 59, 58)) == 0, "premier appel : rien, meme tout pres de l'heure");
        Verifier(liste.Update(Instant(kLundi, 7, 59, 59)) == 0, "une seconde avant : rien");
        Verifier(liste.Update(Instant(kLundi, 8, 0, 0)) == 1, "a l'heure juste : le rappel est du");
        Verifier(liste.Update(Instant(kLundi, 8, 0, 1)) == 0, "la seconde suivante : il ne sonne pas deux fois");
        Verifier(liste.Update(Instant(kLundi, 8, 0, 30)) == 0, "trente secondes apres : rien");
    }

    {
        // L'heure franchie entre deux appels espacés (la carte était occupée).
        ReminderList liste;
        liste.Set(1, Rappel(12, 30, "Dejeuner"));
        liste.Update(Instant(kLundi, 12, 29, 40));
        Verifier(liste.Update(Instant(kLundi, 12, 30, 20)) == 2, "heure franchie en 40 s : du (bit du deuxieme rappel)");
    }

    {
        // Un saut de plus d'une minute : le rappel est perdu.
        ReminderList liste;
        liste.Set(0, Rappel(9, 0, "Reunion"));
        liste.Update(Instant(kLundi, 8, 50));
        Verifier(liste.Update(Instant(kLundi, 9, 5)) == 0, "saut de 15 min par-dessus l'heure : perdu");
        Verifier(liste.Update(Instant(kLundi, 9, 5, 1)) == 0, "et pas rattrape ensuite");
    }

    {
        // L'horloge recule (mise à l'heure) : rien ne sonne.
        ReminderList liste;
        liste.Set(0, Rappel(9, 0, "Reunion"));
        liste.Update(Instant(kLundi, 9, 0, 30));
        Verifier(liste.Update(Instant(kLundi, 8, 59, 59)) == 0, "l'horloge recule : rien");
        Verifier(liste.Update(Instant(kLundi, 9, 0, 0)) == 1, "puis repasse l'heure : du");
    }

    {
        // Les jours : en semaine seulement (bits 0 à 4).
        ReminderList liste;
        liste.Set(0, Rappel(8, 0, "Travail", 0b0011111));
        liste.Update(Instant(kLundi + 4, 7, 59, 59));
        Verifier(liste.Update(Instant(kLundi + 4, 8, 0)) == 1, "vendredi, rappel de semaine : du");
        liste.Update(Instant(kLundi + 5, 7, 59, 59));
        Verifier(liste.Update(Instant(kLundi + 5, 8, 0)) == 0, "samedi, rappel de semaine : rien");
    }

    {
        // Minuit, et deux rappels à la même heure.
        ReminderList liste;
        liste.Set(0, Rappel(0, 0, "Minuit"));
        liste.Set(2, Rappel(0, 0, "Aussi"));
        liste.Update(Instant(kLundi, 23, 59, 59));
        Verifier(liste.Update(Instant(kLundi + 1, 0, 0)) == 0b101, "minuit : le premier et le troisieme sont dus");
    }

    {
        // Ce qui ne sonne pas : coupé, ou sans texte.
        ReminderList liste;
        Reminder coupe = Rappel(8, 0, "Coupe");
        coupe.enabled = false;
        liste.Set(0, coupe);
        liste.Set(1, Rappel(8, 0, ""));
        liste.Update(Instant(kLundi, 7, 59, 59));
        Verifier(liste.Update(Instant(kLundi, 8, 0)) == 0, "rappel coupe et rappel sans texte : rien");
    }

    {
        // Les bornes et l'aller-retour en texte.
        ReminderList liste;
        Verifier(!liste.Set(-1, Rappel(8, 0, "x")), "numero -1 : refuse");
        Verifier(!liste.Set(3, Rappel(8, 0, "x")), "numero 3 : refuse");
        liste.Set(0, Rappel(25, 70, "Barre | et\nretour"));
        Verifier(liste.At(0).hour == 23 && liste.At(0).minute == 59, "heure et minute ramenees dans les bornes");
        Verifier(liste.At(0).text == "Barre   et retour", "barre et retour a la ligne deviennent des espaces");

        liste.Set(1, Rappel(7, 5, "Caf\xC3\xA9 du matin", 0b1100000));
        ReminderList relue;
        relue.Deserialize(liste.Serialize());
        Verifier(relue.At(0).enabled && relue.At(0).hour == 23 && relue.At(0).text == "Barre   et retour", "relecture du premier");
        Verifier(relue.At(1).hour == 7 && relue.At(1).minute == 5 && relue.At(1).days == 0b1100000 &&
                 relue.At(1).text == "Caf\xC3\xA9 du matin", "relecture du deuxieme, accent compris");
        Verifier(!relue.At(2).enabled && relue.At(2).text.empty(), "relecture du troisieme, vide");

        ReminderList abimee;
        abimee.Deserialize("n'importe quoi\n1|6|30|127|Bon\n");
        Verifier(!abimee.At(0).enabled, "ligne illisible : rappel laisse tel quel");
        Verifier(abimee.At(1).enabled && abimee.At(1).hour == 6 && abimee.At(1).text == "Bon", "la ligne suivante est lue");
    }

    printf("\n%s\n", echecs == 0 ? "Tout est juste." : "DES VERIFICATIONS ONT ECHOUE.");
    return echecs == 0 ? 0 : 1;
}
