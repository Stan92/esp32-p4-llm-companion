// ============================================================================
// MessageQueueTest.cpp — Essai sur PC de la file des messages
// ============================================================================
// Compilation et lancement (g++ sous Linux ou WSL, depuis ce dossier) :
//
//   g++ -std=c++20 -Wall -Wextra -I../include MessageQueueTest.cpp ../MessageQueue.cpp -o message_test
//   ./message_test
//
// Le programme écrit une ligne par vérification et rend 0 si tout est juste.
// ============================================================================
#include <cstdio>
#include <string>

#include "MessageQueue.h"

using companion::tools::AddResult;
using companion::tools::Message;
using companion::tools::MessageKind;
using companion::tools::MessageQueue;

static int echecs = 0;

static void Verifier(bool condition, const char* quoi)
{
    printf("%s  %s\n", condition ? "ok   " : "ECHEC", quoi);
    if (!condition)
    {
        echecs++;
    }
}

static Message Mot(const char* texte)
{
    return Message{MessageKind::Note, texte, "", "14:32", ""};
}

static Message Annonce(MessageKind sorte, const char* texte, const char* precision = "")
{
    return Message{sorte, texte, precision, "14:40", ""};
}

int main()
{
    // Les mots se lisent dans l'ordre d'arrivée.
    {
        MessageQueue file;
        Verifier(file.Count() == 0, "file vide au depart");
        Verifier(file.Add(Mot("un")) == AddResult::Added, "premier mot ajoute");
        Verifier(file.Add(Mot("deux")) == AddResult::Added, "second mot ajoute");
        Verifier(file.Count() == 2 && file.Front().text == "un", "le plus ancien est en tete");
        file.Dismiss();
        Verifier(file.Count() == 1 && file.Front().text == "deux", "vu : le suivant passe en tete");
        file.Dismiss();
        file.Dismiss();
        Verifier(file.Count() == 0, "vu sur une file vide : sans effet");
    }

    // Cinq messages au plus : le sixième est refusé, rien n'est effacé.
    {
        MessageQueue file;
        for (int i = 0; i < MessageQueue::kCapacity; i++)
        {
            file.Add(Mot(("mot " + std::to_string(i)).c_str()));
        }
        Verifier(file.Count() == 5, "cinq mots acceptes");
        Verifier(file.Add(Mot("de trop")) == AddResult::Full, "le sixieme est refuse");
        Verifier(file.Count() == 5 && file.Front().text == "mot 0", "la file n'a pas bouge");
        Verifier(file.Add(Annonce(MessageKind::Ok, "fini")) == AddResult::Full, "une annonce aussi, sans annonce a remplacer");
        file.Dismiss();
        Verifier(file.Add(Mot("enfin")) == AddResult::Added, "une place liberee : accepte");
    }

    // Une annonce remplace l'annonce non lue, à la même place ; les mots restent.
    {
        MessageQueue file;
        file.Add(Mot("pain"));
        Verifier(file.Add(Annonce(MessageKind::Error, "tests rouges", "3 sur 465")) == AddResult::Added, "premiere annonce ajoutee");
        file.Add(Mot("poubelle"));
        Verifier(file.Add(Annonce(MessageKind::Ok, "tests verts")) == AddResult::Replaced, "seconde annonce : remplace");
        Verifier(file.Count() == 3, "toujours trois messages");
        file.Dismiss();
        Verifier(file.Front().kind == MessageKind::Ok && file.Front().text == "tests verts" && file.Front().detail.empty(),
                 "l'annonce garde sa place, avec le dernier etat");
        file.Dismiss();
        Verifier(file.Front().text == "poubelle", "le mot suivant n'a pas ete touche");
    }

    // Une annonce remplace même dans une file pleine.
    {
        MessageQueue file;
        file.Add(Annonce(MessageKind::Info, "debut"));
        for (int i = 0; i < 4; i++)
        {
            file.Add(Mot("mot"));
        }
        Verifier(file.Add(Annonce(MessageKind::Ok, "fin")) == AddResult::Replaced && file.Front().text == "fin",
                 "file pleine : l'annonce remplace quand meme la sienne");
    }

    // Le compteur de version change à chaque modification, et seulement alors.
    {
        MessageQueue file;
        const uint32_t depart = file.Version();
        file.Add(Mot("un"));
        const uint32_t apresAjout = file.Version();
        Verifier(apresAjout != depart, "version : change a l'ajout");
        file.Add(Annonce(MessageKind::Ok, "a"));
        file.Add(Annonce(MessageKind::Ok, "b"));
        Verifier(file.Version() != apresAjout, "version : change au remplacement");
        const uint32_t avantVu = file.Version();
        file.Dismiss();
        Verifier(file.Version() != avantVu, "version : change au vu");
        for (int i = 0; i < 10; i++)
        {
            file.Add(Mot("x"));
        }
        const uint32_t pleine = file.Version();
        file.Add(Mot("refuse"));
        Verifier(file.Version() == pleine, "version : inchangee apres un refus");
    }

    // Aller et retour par le texte gardé en mémoire permanente.
    {
        MessageQueue file;
        file.Add(Mot("N\xE2\x80\x99oublie pas le pain !"));
        file.Add(Annonce(MessageKind::Error, "Tests en \xC3\xA9" "chec", "3 tests rouges"));
        file.Add(Message{MessageKind::Note, "sans heure", "", "", ""});

        MessageQueue relue;
        relue.Deserialize(file.Serialize());
        Verifier(relue.Count() == 3, "relecture : trois messages");
        Verifier(relue.Front().text == "N\xE2\x80\x99oublie pas le pain !" && relue.Front().time == "14:32" &&
                     relue.Front().kind == MessageKind::Note,
                 "relecture : le mot, son heure, sa sorte");
        relue.Dismiss();
        Verifier(relue.Front().kind == MessageKind::Error && relue.Front().detail == "3 tests rouges",
                 "relecture : l'annonce et sa precision");
        relue.Dismiss();
        Verifier(relue.Front().text == "sans heure" && relue.Front().time.empty(), "relecture : heure vide");
    }

    // Un texte abîmé ne doit ni planter ni inventer.
    {
        MessageQueue file;
        file.Deserialize("");
        Verifier(file.Count() == 0, "texte vide");
        file.Deserialize("n'importe quoi\nencore\n");
        Verifier(file.Count() == 0, "lignes sans separateurs : ignorees");
        file.Deserialize("9\x1F" "12:00\x1F" "sorte inconnue\x1F\n" "0\x1F" "12:00\x1F" "bon\x1F\n" "0\x1F\x1F\x1F\n");
        Verifier(file.Count() == 1 && file.Front().text == "bon", "sorte inconnue et texte vide : ignores");

        std::string beaucoup;
        for (int i = 0; i < 9; i++)
        {
            beaucoup += "0\x1F\x1Fmot\x1F\n";
        }
        file.Deserialize(beaucoup);
        Verifier(file.Count() == MessageQueue::kCapacity, "pas plus de cinq a la relecture");
    }

    // Un séparateur glissé dans un champ ne casse pas le format.
    {
        MessageQueue file;
        file.Add(Message{MessageKind::Note, "ligne 1\nligne 2\x1F" "fin", "", "10:00", ""});
        MessageQueue relue;
        relue.Deserialize(file.Serialize());
        Verifier(relue.Count() == 1 && relue.Front().text == "ligne 1 ligne 2 fin", "separateurs dans un champ : remplaces par des espaces");
    }

    // Un mot dessiné : le dessin fait l'aller et retour, avec ou sans légende ; la forme
    // d'avant les dessins (quatre champs) se relit toujours.
    {
        MessageQueue file;
        file.Add(Message{MessageKind::Note, "Bonne nuit", "", "21:05", "10a0b2040.3ffff"});
        file.Add(Message{MessageKind::Note, "", "", "21:06", "0000000ff"});
        file.Add(Mot("sans dessin"));

        MessageQueue relue;
        relue.Deserialize(file.Serialize());
        Verifier(relue.Count() == 3, "dessins : trois messages relus");
        Verifier(relue.Front().text == "Bonne nuit" && relue.Front().drawing == "10a0b2040.3ffff" &&
                     relue.Front().time == "21:05",
                 "dessin avec legende");
        relue.Dismiss();
        Verifier(relue.Front().text.empty() && relue.Front().drawing == "0000000ff", "dessin sans legende : garde");
        relue.Dismiss();
        Verifier(relue.Front().text == "sans dessin" && relue.Front().drawing.empty(), "mot sans dessin");

        relue.Deserialize("0\x1F" "12:00\x1F" "ancien\x1F\n" "1\x1F" "12:01\x1F" "annonce\x1F" "detail\n");
        Verifier(relue.Count() == 2 && relue.Front().text == "ancien" && relue.Front().drawing.empty(),
                 "forme d'avant les dessins : relue");
        relue.Dismiss();
        Verifier(relue.Front().detail == "detail", "forme d'avant les dessins : la precision est entiere");
    }

    printf("\n%s (%d echec(s))\n", echecs == 0 ? "TOUT EST JUSTE" : "IL Y A DES ECHECS", echecs);
    return echecs == 0 ? 0 : 1;
}
