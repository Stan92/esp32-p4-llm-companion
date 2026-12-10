// ============================================================================
// DnsAnswerTest.cpp — Essai de BuildDnsAnswer sur PC
// ============================================================================
// BuildDnsAnswer ne touche à aucun matériel : on l'essaie ici, sans la carte.
//
// Compilation et lancement (g++ sous Linux ou WSL, depuis ce dossier) :
//
//   g++ -std=c++20 -Wall -Wextra -I../include DnsAnswerTest.cpp -o dns_test && ./dns_test
//
// Le programme rend 0 si tout est juste, 1 sinon.
// ============================================================================
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "DnsAnswer.h"

using companion::web::BuildDnsAnswer;
using companion::web::kDnsAnswerSize;

static int echecs = 0;

static void Verifier(bool condition, const char* quoi)
{
    printf("%s  %s\n", condition ? "ok    " : "ECHEC ", quoi);
    if (!condition)
    {
        echecs++;
    }
}

// Fabrique une question pour "nom" (« www.exemple.com »), du type donné.
static std::vector<uint8_t> Question(const std::string& nom, int type)
{
    std::vector<uint8_t> paquet = {0x12, 0x34,   // identifiant
                                   0x01, 0x00,   // question ordinaire, « cherche jusqu'au bout »
                                   0, 1, 0, 0, 0, 0, 0, 0};
    size_t debut = 0;
    while (debut <= nom.size())
    {
        size_t fin = nom.find('.', debut);
        if (fin == std::string::npos)
        {
            fin = nom.size();
        }

        paquet.push_back(static_cast<uint8_t>(fin - debut));
        paquet.insert(paquet.end(), nom.begin() + static_cast<long>(debut), nom.begin() + static_cast<long>(fin));
        debut = fin + 1;
    }

    paquet.push_back(0);   // fin du nom
    paquet.push_back(0);
    paquet.push_back(static_cast<uint8_t>(type));
    paquet.push_back(0);
    paquet.push_back(1);   // classe Internet
    return paquet;
}

int main()
{
    const uint8_t adresse[4] = {192, 168, 4, 1};

    // 1. Une question d'adresse IPv4 : la réponse porte notre adresse.
    {
        std::vector<uint8_t> paquet = Question("captive.apple.com", 1);
        const size_t question = paquet.size();
        paquet.resize(512);
        const size_t longueur = BuildDnsAnswer(paquet.data(), question, paquet.size(), adresse);
        Verifier(longueur == question + kDnsAnswerSize, "question IPv4 : reponse de 16 octets de plus");
        Verifier(paquet[0] == 0x12 && paquet[1] == 0x34, "identifiant recopie");
        Verifier((paquet[2] & 0x80) != 0 && (paquet[3] & 0x0F) == 0, "marquee comme reponse, sans erreur");
        Verifier((paquet[2] & 0x01) != 0, "bit de recherche garde");
        Verifier(paquet[7] == 1, "une reponse annoncee");
        Verifier(memcmp(paquet.data() + longueur - 4, adresse, 4) == 0, "notre adresse a la fin");
        Verifier(paquet[question] == 0xC0 && paquet[question + 1] == 0x0C, "le nom renvoie a la question");
    }

    // 2. Une question d'adresse IPv6 (type 28) : réponse vide, sans erreur.
    {
        std::vector<uint8_t> paquet = Question("exemple.com", 28);
        const size_t question = paquet.size();
        paquet.resize(512);
        const size_t longueur = BuildDnsAnswer(paquet.data(), question, paquet.size(), adresse);
        Verifier(longueur == question, "question IPv6 : pas d'octet de plus");
        Verifier(paquet[7] == 0 && (paquet[2] & 0x80) != 0, "zero reponse, marquee comme reponse");
    }

    // 3. Des options après la question (ce que font les téléphones récents) : abandonnées.
    {
        std::vector<uint8_t> paquet = Question("exemple.com", 1);
        const size_t question = paquet.size();
        paquet[11] = 1;   // un enregistrement « additionnel » annoncé
        const uint8_t options[11] = {0, 0, 41, 0x10, 0, 0, 0, 0, 0, 0, 0};
        paquet.insert(paquet.end(), options, options + sizeof(options));
        const size_t recu = paquet.size();
        paquet.resize(512);
        const size_t longueur = BuildDnsAnswer(paquet.data(), recu, paquet.size(), adresse);
        Verifier(longueur == question + kDnsAnswerSize, "options abandonnees : la reponse suit la question");
        Verifier(paquet[11] == 0, "compteur d'options remis a zero");
    }

    // 4. Ce qui n'est pas une question ordinaire : rien à répondre.
    {
        std::vector<uint8_t> reponse = Question("exemple.com", 1);
        reponse[2] |= 0x80;
        reponse.resize(512);
        Verifier(BuildDnsAnswer(reponse.data(), 29, reponse.size(), adresse) == 0, "une reponse recue : ignoree");

        std::vector<uint8_t> court = {1, 2, 3};
        court.resize(512);
        Verifier(BuildDnsAnswer(court.data(), 3, court.size(), adresse) == 0, "paquet trop court : ignore");

        std::vector<uint8_t> deux = Question("exemple.com", 1);
        deux[5] = 2;
        const size_t taille = deux.size();
        deux.resize(512);
        Verifier(BuildDnsAnswer(deux.data(), taille, deux.size(), adresse) == 0, "deux questions : ignore");

        std::vector<uint8_t> coupe = Question("exemple.com", 1);
        coupe.resize(512);
        Verifier(BuildDnsAnswer(coupe.data(), 20, coupe.size(), adresse) == 0, "nom coupe : ignore");

        std::vector<uint8_t> renvoi = Question("exemple.com", 1);
        renvoi[12] = 0xC0;   // un renvoi à la place d'une longueur
        const size_t tailleRenvoi = renvoi.size();
        renvoi.resize(512);
        Verifier(BuildDnsAnswer(renvoi.data(), tailleRenvoi, renvoi.size(), adresse) == 0, "renvoi dans la question : ignore");
    }

    // 5. Pas la place d'écrire la réponse : rien, plutôt que de déborder.
    {
        std::vector<uint8_t> paquet = Question("exemple.com", 1);
        const size_t question = paquet.size();
        paquet.resize(question + kDnsAnswerSize - 1);
        Verifier(BuildDnsAnswer(paquet.data(), question, paquet.size(), adresse) == 0, "tableau trop petit : ignore");
    }

    printf("\n%s (%d echec(s))\n", echecs == 0 ? "Tout est juste" : "DES ECHECS", echecs);
    return echecs == 0 ? 0 : 1;
}
