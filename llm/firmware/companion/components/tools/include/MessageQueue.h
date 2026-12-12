// ============================================================================
// MessageQueue.h — La file des messages reçus, en attente d'être lus
// ============================================================================
// On peut envoyer deux sortes de messages à la carte :
//   - un MOT, écrit à la main dans la page web (« N'oublie pas le pain »), ou DESSINÉ
//     au doigt : il porte alors un dessin, et son texte n'est plus qu'une légende ;
//   - une ANNONCE, envoyée par un programme (« Compilation terminée »), qui dit en
//     plus si tout va bien, si quelque chose a échoué, ou rien de particulier.
//
// Les messages se lisent un par un, du plus ancien au plus récent : l'écran montre
// celui de tête, « Vu » l'efface et fait apparaître le suivant.
//
// Les règles :
//   - cinq messages au plus. La file pleine, un nouveau message est REFUSÉ : mieux
//     vaut le dire à celui qui l'envoie que d'effacer en silence un mot non lu ;
//   - une annonce REMPLACE l'annonce non lue qui s'y trouve déjà, à la même place.
//     Un programme peut en envoyer dix d'affilée : seul le dernier état compte, et
//     les mots écrits à la main ne sont jamais chassés par elles.
//
// Cette classe ne dépend d'aucun matériel : elle s'essaie sur PC
// (host_test/MessageQueueTest.cpp). Elle n'est pas protégée contre les accès
// simultanés : c'est à l'appelant de la garder sous un verrou.
// ============================================================================
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace companion::tools {

    enum class MessageKind
    {
        Note,    // un mot écrit à la main
        Ok,      // une annonce : tout va bien
        Error,   // une annonce : quelque chose a échoué
        Info,    // une annonce, sans plus
    };

    struct Message
    {
        MessageKind kind = MessageKind::Note;
        std::string text;     // le message lui-même
        std::string detail;   // une ligne de précision, pour une annonce (peut être vide)
        std::string time;     // l'heure d'arrivée, déjà écrite (« 14:32 ») ; vide si inconnue
        std::string drawing;  // un mot dessiné : ses traits, au format de Drawing.h (sinon vide)
    };

    enum class AddResult
    {
        Added,      // ajouté au bout de la file
        Replaced,   // a pris la place d'une annonce non lue
        Full,       // refusé : la file est pleine
    };

    class MessageQueue
    {
    public:
        static constexpr int kCapacity = 5;

        // Ajoute un message, selon les règles décrites en tête de fichier.
        AddResult Add(const Message& message);

        int Count() const { return static_cast<int>(messages_.size()); }

        // Le message de tête : celui qu'il faut montrer. La file ne doit pas être vide.
        const Message& Front() const { return messages_.front(); }

        // Efface le message de tête (sans effet si la file est vide).
        void Dismiss();

        // Un compteur qui change à chaque modification de la file : l'appelant le compare
        // à celui qu'il a retenu pour savoir si l'écran est à jour.
        uint32_t Version() const { return version_; }

        // La file sous forme de texte, pour la garder en mémoire permanente, et l'inverse.
        // Un message par ligne ; ses cinq champs sont séparés par le caractère de code 31
        // (« séparateur d'unités »), que ni un clavier ni un navigateur ne produisent.
        // Le cinquième, le dessin, peut manquer : c'est la forme d'avant les dessins.
        std::string Serialize() const;
        void Deserialize(std::string_view text);

    private:
        std::vector<Message> messages_;
        uint32_t version_ = 0;
    };

} // namespace companion::tools
