// ============================================================================
// WebServer.h — La page web de la carte
// ============================================================================
// La carte sert une petite page à tout navigateur du même réseau Wi-Fi :
// les mesures du moment, les courbes des dernières 24 heures, et le journal des
// mesures à télécharger. Quatre adresses :
//
//   /              la page elle-même (un seul fichier, page.html, rangé dans le
//                  firmware avec ses styles et son programme) ;
//   /api/etat      les mesures du moment, en JSON ;
//   /api/courbes   les mesures des dernières 24 heures, en JSON ;
//   /journal.csv   tout le journal gardé en flash, au format CSV (tableur).
//
// La page ne contient aucune valeur : son programme (JavaScript) demande
// /api/etat toutes les dix secondes et remplit les cases. Comparaison C# : une
// API web minimale, et une page statique qui l'appelle avec fetch.
//
// D'où viennent les données ? Le serveur ne connaît ni le capteur ni le journal.
// Il les demande à un IWebSource, que le programme principal lui fournit. C'est
// aussi là que se règle la question des tâches : le serveur web a sa propre
// tâche, et c'est à la source de rendre des copies cohérentes de données que
// d'autres tâches modifient.
//
// Aucun mot de passe : la page ne fait que MONTRER des mesures, à qui est déjà
// sur le réseau de la maison.
// ============================================================================
#pragma once

#include <cstdint>
#include <span>
#include <string>

#include "EnvironmentHistory.h"   // HistorySample : une mesure datée

namespace companion::web {

    // Les mesures du moment, telles que la page les affiche.
    struct WebStatus
    {
        std::string name;              // le nom de la carte (« compagnon-3fa2 »)
        std::string city;              // le lieu, s'il est connu
        bool measured = false;         // faux tant que le capteur n'a rien donné
        int temperatureTenths = 0;     // dixièmes de degré : 231 = 23,1 degrés
        int humidity = 0;              // pour cent
        std::string air;               // « bas », « moyen » ou « haut » : la charge de l'air
        float pressureHpa = 0.0f;      // 0 = inconnue
        std::string trend;             // « forte baisse », « stable »… ; vide = inconnue
        int trendDirection = 0;        // -1 la pression baisse, 0 stable ou inconnue, +1 elle monte
        bool windowOpen = false;       // la carte voit une fenêtre ouverte
        uint32_t epochSeconds = 0;     // l'heure de la mesure (secondes depuis 1970, UTC) ; 0 = inconnue
        int utcOffsetSeconds = 0;      // le décalage du lieu, pour écrire l'heure locale
    };

    // Ce que le serveur demande au reste du programme. Les trois méthodes sont
    // appelées depuis la tâche du serveur web : elles doivent rendre des copies.
    class IWebSource
    {
    public:
        virtual ~IWebSource() = default;

        // Les mesures du moment.
        virtual void Status(WebStatus& status) = 0;

        // Les mesures des dernières 24 heures, de la plus ancienne à la plus récente.
        // Renvoie le nombre de mesures recopiées dans "destination".
        virtual int Recent(std::span<sensors::HistorySample> destination) = 0;

        // Tout le journal gardé en flash, de la plus ancienne mesure à la plus récente.
        // Renvoie le nombre de mesures recopiées dans "destination".
        virtual int Journal(std::span<sensors::HistorySample> destination) = 0;

        // Le nombre de mesures que le journal peut contenir (pour réserver la place).
        virtual int JournalCapacity() const = 0;
    };

    class WebServer
    {
    public:
        // Démarre le serveur sur le port 80. À appeler une fois le Wi-Fi connecté.
        // "source" doit vivre aussi longtemps que le serveur. Sans effet s'il tourne déjà.
        bool Start(IWebSource& source);

        bool Running() const { return server_ != nullptr; }

    private:
        void* server_ = nullptr;         // httpd_handle_t, gardé opaque pour ne pas imposer son en-tête
        IWebSource* source_ = nullptr;
    };

} // namespace companion::web
