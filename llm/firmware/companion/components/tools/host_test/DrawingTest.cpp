// ============================================================================
// DrawingTest.cpp — Essai sur PC de la lecture d'un dessin
// ============================================================================
// Compilation et lancement (g++ sous Linux ou WSL, depuis ce dossier) :
//
//   g++ -std=c++20 -Wall -Wextra -I../include DrawingTest.cpp ../Drawing.cpp -o drawing_test
//   ./drawing_test
//
// Le programme écrit une ligne par vérification et rend 0 si tout est juste.
// ============================================================================
#include <cstdio>
#include <string>
#include <vector>

#include "Drawing.h"

using companion::tools::DecodeDrawing;
using companion::tools::DrawingStroke;
using companion::tools::kDrawingMaxPoints;
using companion::tools::kDrawingMaxStrokes;

static int echecs = 0;

static void Verifier(bool condition, const char* quoi)
{
    printf("%s  %s\n", condition ? "ok   " : "ECHEC", quoi);
    if (!condition)
    {
        echecs++;
    }
}

// true si le texte est refusé ET laisse la liste vide.
static bool Refuse(const std::string& texte)
{
    std::vector<DrawingStroke> traits(3);   // non vide au départ : le refus doit la vider
    return !DecodeDrawing(texte, traits) && traits.empty();
}

int main()
{
    std::vector<DrawingStroke> traits;

    // Un dessin de deux traits.
    Verifier(DecodeDrawing("10a0b2040.3ffff", traits), "deux traits acceptes");
    Verifier(traits.size() == 2, "deux traits lus");
    Verifier(traits[0].color == 1 && traits[0].points.size() == 2, "premier trait : couleur 1, deux points");
    Verifier(traits[0].points[0].x == 0x0a && traits[0].points[0].y == 0x0b, "premier point");
    Verifier(traits[0].points[1].x == 0x20 && traits[0].points[1].y == 0x40, "second point");
    Verifier(traits[1].color == 3 && traits[1].points.size() == 1 && traits[1].points[0].x == 255 &&
                 traits[1].points[0].y == 255,
             "second trait : un point pose en (255, 255)");

    // Majuscules et minuscules.
    Verifier(DecodeDrawing("0AbCd", traits) && traits[0].points[0].x == 0xAB && traits[0].points[0].y == 0xCD,
             "chiffres hexadecimaux en majuscules");
    Verifier(DecodeDrawing("5abcd", traits) && traits[0].color == 5, "couleur 5 : la derniere");

    // Tout ce qui n'a pas la forme attendue est refusé.
    Verifier(Refuse(""), "texte vide");
    Verifier(Refuse("."), "un point seul");
    Verifier(Refuse("1"), "une couleur sans point");
    Verifier(Refuse("10a0b20"), "un point incomplet");
    Verifier(Refuse("60a0b"), "couleur 6 : inconnue");
    Verifier(Refuse("a0a0b"), "couleur qui n'est pas un chiffre");
    Verifier(Refuse("10a0g"), "caractere qui n'est pas hexadecimal");
    Verifier(Refuse("10a0b."), "point final : un trait vide");
    Verifier(Refuse("10a0b..20a0b"), "deux points de suite : un trait vide");
    Verifier(Refuse(".10a0b"), "point initial : un trait vide");
    Verifier(Refuse("10a0b 20a0b"), "espace");

    // Les limites : nombre de points, nombre de traits.
    {
        std::string juste = "0";
        for (int i = 0; i < kDrawingMaxPoints; i++)
        {
            juste += "1020";
        }
        Verifier(DecodeDrawing(juste, traits) && traits[0].points.size() == static_cast<size_t>(kDrawingMaxPoints),
                 "le nombre maximal de points est accepte");
        Verifier(Refuse(juste + "1020"), "un point de trop : refuse");

        std::string beaucoup;
        for (int i = 0; i < kDrawingMaxStrokes; i++)
        {
            beaucoup += (i == 0 ? "" : ".");
            beaucoup += "01020";
        }
        Verifier(DecodeDrawing(beaucoup, traits) && traits.size() == static_cast<size_t>(kDrawingMaxStrokes),
                 "le nombre maximal de traits est accepte");
        Verifier(Refuse(beaucoup + ".01020"), "un trait de trop : refuse");
    }

    printf("\n%s (%d echec(s))\n", echecs == 0 ? "TOUT EST JUSTE" : "IL Y A DES ECHECS", echecs);
    return echecs == 0 ? 0 : 1;
}
