// ============================================================================
// QuoteParserTest.cpp — Essai sur PC de la lecture des citations
// ============================================================================
// Compilation et lancement (g++ sous Linux ou WSL, depuis ce dossier) :
//
//   g++ -std=c++20 -Wall -Wextra -I../include QuoteParserTest.cpp ../QuoteParser.cpp -o quote_test
//   ./quote_test
//
// Le programme écrit une ligne par vérification et rend 0 si tout est juste.
// ============================================================================
#include <cstdio>
#include <string>
#include <vector>

#include "QuoteParser.h"

using companion::wifi::ParseQuotes;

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
    // Une réponse du service, raccourcie à deux citations (l'apostrophe courbe est en UTF-8).
    {
        std::vector<std::string> citations;
        const int nombre = ParseQuotes(
            "[{\"content\":\"Le doute est le commencement de la sagesse.\",\"author\":\"Aristote\"},"
            "{\"content\":\"La fatalit\xC3\xA9 triomphe d\xC3\xA8s que l\xE2\x80\x99on croit en elle.\","
            "\"author\":\"Simone de Beauvoir\"}]",
            citations);
        Verifier(nombre == 2 && citations.size() == 2, "deux citations lues");
        Verifier(citations.size() == 2 && citations[0] == "Le doute est le commencement de la sagesse.",
                 "la premiere, sans son auteur");
        Verifier(citations.size() == 2 &&
                     citations[1] == "La fatalit\xC3\xA9 triomphe d\xC3\xA8s que l\xE2\x80\x99on croit en elle.",
                 "les octets UTF-8 sont gardes tels quels");
    }

    // Les échappements de JSON.
    {
        std::vector<std::string> citations;
        ParseQuotes("[{\"content\":\"Il dit : \\\"oui\\\".\"},{\"content\":\"a\\\\b\\/c\"},"
                    "{\"content\":\"\\u00e9t\\u00E9\"},{\"content\":\"l\\u2019eau\"},{\"content\":\"un\\ndeux\"},"
                    "{\"content\":\"\\ud83d\\ude00\"}]",
                    citations);
        Verifier(citations.size() == 6, "six citations avec echappements");
        Verifier(citations.size() == 6 && citations[0] == "Il dit : \"oui\".", "guillemets echappes");
        Verifier(citations.size() == 6 && citations[1] == "a\\b/c", "barres obliques echappees");
        Verifier(citations.size() == 6 && citations[2] == "\xC3\xA9t\xC3\xA9", "\\u00e9 devient deux octets UTF-8");
        Verifier(citations.size() == 6 && citations[3] == "l\xE2\x80\x99" "eau", "\\u2019 devient trois octets");
        Verifier(citations.size() == 6 && citations[4] == "un deux", "retour a la ligne devient une espace");
        Verifier(citations.size() == 6 && citations[5] == "\xF0\x9F\x98\x80", "paire de substitution : quatre octets");
    }

    // Le ménage : espaces autour, citation vide, doublon.
    {
        std::vector<std::string> citations;
        const int nombre = ParseQuotes(
            "[{\"content\":\"  Bonjour. \"},{\"content\":\"\"},{\"content\":\"Bonjour.\"},{\"content\":\"   \"}]", citations);
        Verifier(nombre == 1 && citations.size() == 1 && citations[0] == "Bonjour.",
                 "espaces retires, vide et doublon ignores");
    }

    // Une liste qui contient déjà des citations : on ajoute à la suite, sans doublon.
    {
        std::vector<std::string> citations = {"Bonjour."};
        const int nombre = ParseQuotes("[{\"content\":\"Bonjour.\"},{\"content\":\"Bonsoir.\"}]", citations);
        Verifier(nombre == 1 && citations.size() == 2 && citations[1] == "Bonsoir.", "ajout a une liste existante");
    }

    // Les réponses inattendues ne doivent ni planter ni inventer.
    {
        std::vector<std::string> citations;
        Verifier(ParseQuotes("", citations) == 0, "reponse vide");
        Verifier(ParseQuotes("<html>erreur 502</html>", citations) == 0, "page d'erreur");
        Verifier(ParseQuotes("[{\"content\":12},{\"content\":null}]", citations) == 0, "valeur qui n'est pas une chaine");
        Verifier(ParseQuotes("[{\"content\":\"coupee au mil", citations) == 0, "chaine non terminee");
        Verifier(ParseQuotes("[{\"content\":\"mauvais \\u12\"}]", citations) == 0, "\\u incomplet");
        Verifier(ParseQuotes("[{\"content\" : \"avec espaces\"}]", citations) == 1, "espaces autour des deux-points");
        Verifier(ParseQuotes("[{\"content\":\"finit par \\\\\"}]", citations) == 1 && citations.back() == "finit par \\",
                 "barre inverse en fin de chaine");
    }

    printf("\n%s (%d echec(s))\n", echecs == 0 ? "TOUT EST JUSTE" : "IL Y A DES ECHECS", echecs);
    return echecs == 0 ? 0 : 1;
}
