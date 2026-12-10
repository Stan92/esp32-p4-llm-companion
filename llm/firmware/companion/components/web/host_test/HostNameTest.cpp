// ============================================================================
// HostNameTest.cpp — Essai sur PC de la règle des noms de carte
// ============================================================================
// Compilation et lancement (g++ sous Linux ou WSL, depuis ce dossier) :
//
//   g++ -std=c++20 -Wall -Wextra -I../include HostNameTest.cpp -o hostname_test
//   ./hostname_test
//
// Le programme écrit une ligne par vérification et rend 0 si tout est juste.
// ============================================================================
#include <cstdio>
#include <string>

#include "HostName.h"

using companion::web::IsValidHostName;

static int echecs = 0;

static void Verifier(bool condition, const char* quoi)
{
    printf("%s  %s\n", condition ? "ok   " : "ECHEC", quoi);
    if (!condition)
    {
        echecs++;
    }
}

int main()
{
    Verifier(IsValidHostName("bureau"), "bureau : accepte");
    Verifier(IsValidHostName("compagnon-7a65"), "compagnon-7a65 : accepte");
    Verifier(IsValidHostName("a"), "une seule lettre : accepte");
    Verifier(IsValidHostName("salon2"), "lettres et chiffres : accepte");
    Verifier(IsValidHostName(std::string(32, 'a')), "32 caracteres : accepte");

    Verifier(!IsValidHostName(""), "vide : refuse");
    Verifier(!IsValidHostName(std::string(33, 'a')), "33 caracteres : refuse");
    Verifier(!IsValidHostName("mon bureau"), "espace : refuse");
    Verifier(!IsValidHostName("Bureau"), "majuscule : refuse");
    Verifier(!IsValidHostName("bureau.local"), "point : refuse");
    Verifier(!IsValidHostName("-bureau"), "tiret au debut : refuse");
    Verifier(!IsValidHostName("bureau-"), "tiret a la fin : refuse");
    Verifier(!IsValidHostName("bur\xC3\xA9" "au"), "lettre accentuee : refuse");
    Verifier(!IsValidHostName("bureau_2"), "tiret bas : refuse");
    Verifier(!IsValidHostName("a/b"), "barre oblique : refuse");

    printf("%s : %d echec(s)\n", echecs == 0 ? "TOUT EST JUSTE" : "IL Y A DES ERREURS", echecs);
    return echecs == 0 ? 0 : 1;
}
