// ============================================================================
// HistoryStoreTest.cpp — Essai du journal des mesures, sur PC
// ============================================================================
// HistoryStore ne connaît que l'interface IHistoryStorage : on peut donc lui donner
// une FAUSSE flash, un simple tableau en mémoire vive, et l'essayer sans carte.
// La fausse flash imite les deux contraintes d'une vraie : l'effacement met tous
// les octets à 0xFF, et l'écriture ne peut que passer des bits de 1 à 0.
//
// Ce programme ne fait pas partie du firmware. Pour le compiler et le lancer
// (g++ sous Linux ou WSL, depuis ce dossier) :
//
//   g++ -std=c++20 -Wall -Wextra -I../include HistoryStoreTest.cpp ../HistoryStore.cpp -o history_test
//   ./history_test
//
// Il affiche une ligne par essai et rend le code 0 si tout est juste.
// ============================================================================
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "HistoryStore.h"

using companion::sensors::HistorySample;
using companion::sensors::HistoryStore;
using companion::sensors::IHistoryStorage;

// ---------------------------------------------------------------------------
// La fausse flash.
// ---------------------------------------------------------------------------
class FakeFlash : public IHistoryStorage
{
public:
    explicit FakeFlash(int sectors) : bytes_(static_cast<size_t>(sectors) * HistoryStore::kSectorSize, 0xFF) {}

    size_t Size() const override { return bytes_.size(); }

    bool Read(size_t offset, void* destination, size_t length) override
    {
        if (offset + length > bytes_.size())
        {
            return false;
        }
        memcpy(destination, bytes_.data() + offset, length);
        return true;
    }

    bool Write(size_t offset, const void* source, size_t length) override
    {
        if (offset + length > bytes_.size())
        {
            return false;
        }

        // « &= » : un bit ne reste à 1 que s'il l'était déjà ET que la donnée le veut.
        // Écrire sur une case non effacée donne donc un mélange, comme sur une vraie flash.
        const uint8_t* data = static_cast<const uint8_t*>(source);
        for (size_t i = 0; i < length; i++)
        {
            bytes_[offset + i] &= data[i];
        }
        return true;
    }

    bool Erase(size_t offset, size_t length) override
    {
        if (offset % HistoryStore::kSectorSize != 0 || length % HistoryStore::kSectorSize != 0 ||
            offset + length > bytes_.size())
        {
            return false;
        }
        memset(bytes_.data() + offset, 0xFF, length);
        erases_++;
        return true;
    }

    int Erases() const { return erases_; }

    // Accès direct aux octets, pour abîmer une case comme le ferait une coupure de courant.
    uint8_t& At(size_t offset) { return bytes_[offset]; }

private:
    std::vector<uint8_t> bytes_;
    int erases_ = 0;
};

// ---------------------------------------------------------------------------
// Petits outils d'essai.
// ---------------------------------------------------------------------------
static int echecs = 0;

static void Verifier(bool condition, const char* nom)
{
    printf("%s  %s\n", condition ? "ok    " : "ECHEC ", nom);
    if (!condition)
    {
        echecs++;
    }
}

// La mesure numéro n : chaque champ dépend de n, pour reconnaître une mesure déplacée.
static HistorySample Mesure(int n)
{
    HistorySample mesure;
    mesure.epochSeconds = 1800000000u + static_cast<uint32_t>(n) * 300u;
    mesure.temperatureTenths = static_cast<int16_t>(200 + n % 100);
    mesure.humidity = static_cast<int16_t>(30 + n % 50);
    mesure.gasHundredOhms = static_cast<int16_t>(100 + n % 1000);
    mesure.pressureTenths = static_cast<uint16_t>(9800 + n % 600);
    return mesure;
}

static bool Egales(const HistorySample& a, const HistorySample& b)
{
    return a.epochSeconds == b.epochSeconds && a.temperatureTenths == b.temperatureTenths &&
           a.humidity == b.humidity && a.gasHundredOhms == b.gasHundredOhms &&
           a.pressureTenths == b.pressureTenths;
}

// Les "nombre" dernières mesures lues sont-elles exactement premiere, premiere + 1… ?
static bool SuiteAttendue(HistoryStore& journal, int capacite, int nombre, int premiere)
{
    std::vector<HistorySample> lues(static_cast<size_t>(capacite));
    if (journal.ReadLast(lues) != nombre)
    {
        return false;
    }
    for (int i = 0; i < nombre; i++)
    {
        if (!Egales(lues[static_cast<size_t>(i)], Mesure(premiere + i)))
        {
            return false;
        }
    }
    return true;
}

int main()
{
    const int parSecteur = HistoryStore::kRecordsPerSector;

    // 1. Une zone vierge : le journal se crée, vide.
    {
        FakeFlash flash(4);
        HistoryStore journal(flash);
        Verifier(journal.Open(), "zone vierge : ouverture");
        Verifier(SuiteAttendue(journal, 288, 0, 0), "zone vierge : aucune mesure");
    }

    // 2. Une zone trop petite ou absente est refusée.
    {
        FakeFlash unSecteur(1);
        HistoryStore petit(unSecteur);
        Verifier(!petit.Open(), "un seul secteur : refus");

        FakeFlash vide(0);
        HistoryStore absent(vide);
        Verifier(!absent.Open(), "zone absente : refus");
        Verifier(!absent.Append(Mesure(0)), "zone absente : pas d'ecriture");
    }

    // 3. Quelques mesures, puis un « redémarrage » : un nouvel objet sur la même flash.
    {
        FakeFlash flash(4);
        {
            HistoryStore journal(flash);
            journal.Open();
            bool ecrit = true;
            for (int n = 0; n < 10; n++)
            {
                ecrit = journal.Append(Mesure(n)) && ecrit;
            }
            Verifier(ecrit, "dix mesures : ecriture");
            Verifier(SuiteAttendue(journal, 288, 10, 0), "dix mesures : relecture");
            Verifier(SuiteAttendue(journal, 4, 4, 6), "dix mesures : les quatre dernieres");
        }

        HistoryStore apres(flash);
        Verifier(apres.Open(), "redemarrage : ouverture");
        Verifier(SuiteAttendue(apres, 288, 10, 0), "redemarrage : les dix mesures sont la");
        apres.Append(Mesure(10));
        Verifier(SuiteAttendue(apres, 288, 11, 0), "redemarrage : la suite s'ajoute au bon endroit");
        Verifier(flash.Erases() == 1, "redemarrage : aucun effacement de plus");
    }

    // 4. Passage d'un secteur au suivant, avec un redémarrage à chaque mesure autour
    //    de la frontière (le cas « secteur exactement plein » compris).
    {
        FakeFlash flash(4);
        bool juste = true;
        for (int n = 0; n < parSecteur + 5; n++)
        {
            HistoryStore journal(flash);   // un redémarrage avant chaque mesure
            juste = journal.Open() && journal.Append(Mesure(n)) && juste;
            const int attendues = n + 1 < 288 ? n + 1 : 288;
            juste = SuiteAttendue(journal, 288, attendues, n + 1 - attendues) && juste;
        }
        Verifier(juste, "frontiere de secteur : suite intacte a chaque redemarrage");
        Verifier(flash.Erases() == 2, "frontiere de secteur : un seul effacement de plus");
    }

    // 5. Le tour complet : on écrit trois fois la capacité de la zone. Les plus
    //    anciennes mesures disparaissent, les plus récentes sont toujours là.
    {
        const int secteurs = 4;
        FakeFlash flash(secteurs);
        HistoryStore journal(flash);
        journal.Open();
        const int total = secteurs * parSecteur * 3 + 17;
        bool ecrit = true;
        for (int n = 0; n < total; n++)
        {
            ecrit = journal.Append(Mesure(n)) && ecrit;
        }
        Verifier(ecrit, "tour complet : ecriture");
        Verifier(SuiteAttendue(journal, 288, 288, total - 288), "tour complet : les 288 dernieres");

        // Tout ce qui reste : les secteurs pleins encore présents, plus le secteur courant.
        const int restantes = (secteurs - 1) * parSecteur + total % parSecteur;
        Verifier(SuiteAttendue(journal, secteurs * parSecteur, restantes, total - restantes),
                 "tour complet : tout ce qui reste, dans l'ordre");

        HistoryStore apres(flash);
        Verifier(apres.Open() && SuiteAttendue(apres, 288, 288, total - 288), "tour complet : apres redemarrage");
    }

    // 6. Coupure de courant pendant une écriture : une case abîmée au milieu.
    {
        FakeFlash flash(4);
        HistoryStore journal(flash);
        journal.Open();
        for (int n = 0; n < 6; n++)
        {
            journal.Append(Mesure(n));
        }

        // On abîme la case de la mesure 3 : un octet de la température passe à 0.
        const size_t caseTrois = HistoryStore::kHeaderSize + 3 * HistoryStore::kRecordSize;
        flash.At(caseTrois + 4) = 0x00;

        std::vector<HistorySample> lues(288);
        const int nombre = journal.ReadLast(lues);
        const bool sansLaTrois = nombre == 5 && Egales(lues[2], Mesure(2)) && Egales(lues[3], Mesure(4)) &&
                                 Egales(lues[4], Mesure(5));
        Verifier(sansLaTrois, "case abimee : ignoree, les autres sont lues");

        // La DERNIÈRE case abîmée (écriture interrompue) : au redémarrage, la mesure
        // suivante doit aller dans la case d'après, pas par-dessus.
        const size_t caseCinq = HistoryStore::kHeaderSize + 5 * HistoryStore::kRecordSize;
        flash.At(caseCinq + 10) = 0x00;
        HistoryStore apres(flash);
        apres.Open();
        apres.Append(Mesure(6));
        const int apresNombre = apres.ReadLast(lues);
        Verifier(apresNombre == 5 && Egales(lues[3], Mesure(4)) && Egales(lues[4], Mesure(6)),
                 "derniere case abimee : la suivante est ecrite apres");
    }

    // 7. Coupure de courant pendant le changement de secteur : le nouveau secteur est
    //    effacé mais son en-tête n'a pas été écrit.
    {
        FakeFlash flash(4);
        {
            HistoryStore journal(flash);
            journal.Open();
            for (int n = 0; n < parSecteur; n++)
            {
                journal.Append(Mesure(n));
            }
        }
        flash.Erase(HistoryStore::kSectorSize, HistoryStore::kSectorSize);   // secteur 1 effacé, sans en-tête

        HistoryStore apres(flash);
        Verifier(apres.Open(), "changement de secteur interrompu : ouverture");
        apres.Append(Mesure(parSecteur));
        Verifier(SuiteAttendue(apres, 288, 288, parSecteur + 1 - 288),
                 "changement de secteur interrompu : rien de perdu");
    }

    // 8. Une mesure sans heure (carte sans Wi-Fi) et des valeurs négatives.
    {
        FakeFlash flash(2);
        HistoryStore journal(flash);
        journal.Open();
        HistorySample froid;
        froid.epochSeconds = 0;
        froid.temperatureTenths = -125;
        froid.humidity = 95;
        froid.gasHundredOhms = 0;
        journal.Append(froid);

        std::vector<HistorySample> lues(4);
        Verifier(journal.ReadLast(lues) == 1 && Egales(lues[0], froid), "heure inconnue et temperature negative");
    }

    printf("\n%s (%d echec(s))\n", echecs == 0 ? "Tout est juste" : "Des essais ont echoue", echecs);
    return echecs == 0 ? 0 : 1;
}
