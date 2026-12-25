// ============================================================================
// WebServer.h — La page web de la carte
// ============================================================================
// La carte sert une petite page à tout navigateur du même réseau Wi-Fi :
// les mesures du moment, les courbes des dernières 24 heures, le journal des
// mesures à télécharger, et les réglages de la carte. Cinq adresses :
//
//   /              la page elle-même (un seul fichier, page.html, rangé dans le
//                  firmware avec ses styles et son programme) ;
//   /api/etat      les mesures du moment, en JSON ;
//   /api/courbes   les mesures des dernières 24 heures, en JSON ;
//   /journal.csv   tout le journal gardé en flash, au format CSV (tableur) ;
//   /api/reglages  lue (GET), elle rend les réglages et le réveil en JSON ;
//                  écrite (POST), elle en change un ou plusieurs. Le corps de la
//                  requête est une liste « clé=valeur&clé=valeur », comme celle
//                  d'un formulaire ; seules les clés présentes changent.
//
// S'y ajoutent /api/wifi, /api/message, /api/heure, et /ws : le canal permanent
// (websocket) par lequel la carte pousse à la page ce qui change.
//
// La page ne contient aucune valeur : son programme (JavaScript) lit ces adresses
// au chargement et remplit les cases, puis reste branché sur /ws. Comparaison C# :
// une API web minimale, une page statique qui l'appelle avec fetch, et un canal
// à la manière de SignalR pour les mises à jour.
//
// D'où viennent les données ? Le serveur ne connaît ni le capteur ni le journal.
// Il les demande à un IWebSource, que le programme principal lui fournit. C'est
// aussi là que se règle la question des tâches : le serveur web a sa propre
// tâche, et c'est à la source de rendre des copies cohérentes de données que
// d'autres tâches modifient.
//
// Aucun mot de passe : tout appareil du réseau de la maison peut lire les mesures
// et changer les réglages (volume, luminosité, veille, réveil, nom de la carte).
// ============================================================================
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "EnvironmentHistory.h"   // HistorySample : une mesure datée

namespace companion::web {

    // Les mesures du moment, telles que la page les affiche.
    struct WebStatus
    {
        std::string name;              // le nom de la carte (« compagnon-3fa2 »)
        std::string city;              // le lieu, s'il est connu
        bool sensor = true;            // faux : le capteur d'ambiance n'est pas branché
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
        bool clockSet = false;         // faux : la carte ne connaît pas l'heure (pas d'Internet)
    };

    // La santé de la carte : sa mémoire vive. La carte en a deux : la mémoire INTERNE,
    // rapide et petite, où vivent les piles des tâches, les pilotes et le réseau ; et la
    // PSRAM, 32 Mo plus lents, où vont les gros blocs (le modèle, les images, le son).
    // C'est l'interne qui peut manquer. Il n'y a pas de ramasse-miettes : trois nombres
    // disent où elle en est.
    struct WebHealth
    {
        int freeKb = 0;        // mémoire interne libre à l'instant, en Ko
        int lowestKb = 0;      // le plus bas qu'elle ait atteint depuis le démarrage : attrape les pics
        int largestKb = 0;     // le plus grand bloc libre d'un seul tenant : une mémoire en
                               // miettes peut refuser un gros bloc tout en étant « libre »
        int psramFreeKb = 0;   // PSRAM libre, en Ko
        uint32_t uptimeSeconds = 0;   // depuis combien de temps la carte est allumée
    };

    // Où en est le Wi-Fi de la carte, pour la section « Wi-Fi » de la page.
    struct WebWifi
    {
        bool accessPoint = false;   // la carte a créé son propre réseau
        bool connected = false;     // elle est connectée à un réseau
        std::string network;        // le nom de ce réseau
        std::string address;        // l'adresse de la carte sur ce réseau
        // Seulement quand la carte a créé son réseau : de quoi le rejoindre. Le mot de passe,
        // et le code QR que les téléphones savent lire (« WIFI:T:WPA;S:nom;P:… »), donné en
        // grille de qrSize × qrSize cases, « 1 » pour une case noire. La page les montre :
        // quiconque peut l'ouvrir est déjà sur l'un des deux réseaux de la carte.
        // CE MOT DE PASSE NE DOIT JAMAIS ÊTRE ÉCRIT DANS UN LOG.
        std::string accessPointPassword;
        std::string qrCells;
        int qrSize = 0;
        std::string attempt;        // la dernière tentative demandée par la page, sous la forme
                                    // d'un mot que la page sait lire : « en cours », « connecte »,
                                    // « mot_de_passe », « introuvable », « echec » ; vide = aucune
    };

    // Ce que la page peut demander à la carte elle-même.
    enum class WebBoardAction
    {
        Restart,          // redémarrer
        Shutdown,         // s'arrêter : elle ne repart qu'en étant débranchée puis rebranchée
        AccessPointOn,    // créer son propre réseau Wi-Fi, en plus de celui où elle est connectée
        AccessPointOff,   // le supprimer
    };

    // Un réseau à portée de la carte, proposé par la page.
    struct WebNetwork
    {
        std::string name;
        int signal = 0;         // en dBm : -50 = très bon, -85 = faible
        bool secured = false;   // il demande un mot de passe
    };

    // Les réglages que la page peut lire et changer.
    struct WebSettings
    {
        std::string name;            // le nom de la carte, qui est aussi son adresse (nom.local)
        int volume = 60;             // 0 (muet) à 100
        int brightness = 80;         // 10 à 100
        int idleSeconds = 60;        // délai avant l'horloge de veille ; 0 = jamais
        bool autoStandby = true;     // veille automatique de l'écran
        int offSeconds = 15 * 60;    // délai avant l'extinction de l'écran ; 0 = jamais
        bool wakeOnMotion = true;    // le détecteur de mouvement rallume l'écran
        bool flipped = false;        // l'écran est retourné de 180 degrés
        bool greetings = true;       // la carte dit bonjour le matin et bonsoir le soir
        bool quotes = true;          // une citation sous l'horloge de veille
        bool faceMood = true;        // le visage suit la pièce et la date (goutte de sueur, bonnet…)
        bool nightEnabled = true;    // la plage de nuit : ni alerte ni son d'arrivée, écran éteint
        int nightFrom = 23 * 60;     // son début, en minutes depuis minuit (0 à 1439)
        int nightTo = 7 * 60;        // sa fin
        bool alarmEnabled = false;   // le réveil
        int alarmHour = 7;           // 0 à 23
        int alarmMinute = 0;         // 0 à 59
        int alarmDays = 0b0011111;   // un bit par jour coché : bit 0 = lundi … bit 6 = dimanche
    };

    // Un rappel à heure fixe, tel que la page le lit et l'écrit.
    struct WebReminder
    {
        bool enabled = false;
        int hour = 8;        // 0 à 23
        int minute = 0;      // 0 à 59
        int days = 127;      // un bit par jour : bit 0 = lundi … bit 6 = dimanche
        std::string text;    // ce que la carte affichera à l'heure dite
    };

    // Ce que la carte a fait d'un message envoyé par « /api/message ».
    enum class WebMessageResult
    {
        Added,      // ajouté à la file des messages à lire
        Replaced,   // une annonce : elle a remplacé l'annonce non lue
        Full,       // refusé : la carte a déjà son compte de messages non lus
        Empty,      // refusé : aucun caractère affichable
        TooLong,    // refusé : texte ou précision trop longs
        BadDrawing, // refusé : le dessin n'a pas la forme attendue, ou il est trop grand
    };

    // ---- « Sous le capot » : le relevé de la dernière réponse du modèle ----

    // Un token que le modèle envisageait, et la probabilité qu'il lui donnait.
    struct WebTraceCandidate
    {
        std::string text;
        float percent = 0.0f;
    };

    // Un token écrit par le modèle.
    struct WebTraceToken
    {
        std::string text;            // le token choisi ; vide si "end"
        bool end = false;            // true : le modèle a choisi de s'arrêter là
        float percent = 0.0f;        // la probabilité que le modèle lui donnait
        float millis = 0.0f;         // son temps de calcul
        int allowed = 0;             // tokens que la grammaire laissait permis à cet endroit
        WebTraceCandidate best[3];   // les trois favoris du modèle
    };

    // Un morceau de l'échange : écrit par le code (la demande, le résultat d'un outil) ou
    // par le modèle (un appel d'outil, la phrase).
    struct WebTraceStep
    {
        bool model = false;
        std::string text;                    // un morceau du code
        std::vector<WebTraceToken> tokens;   // un morceau du modèle, token par token
    };

    struct WebTrace
    {
        uint32_t number = 0;         // augmente à chaque réponse : 0 = aucune encore
        std::string origin;          // « page » : demandée depuis la page ; « carte » sinon
        std::string request;         // « <intent=meteo> »
        std::string phrase;          // la phrase du modèle, avec ses marqueurs
        std::string text;            // la phrase affichée, marqueurs remplacés
        std::string problem;         // la raison d'un échec ; vide sinon
        bool success = false;
        int readTokens = 0;          // tokens lus par le modèle (demande, résultats)
        int reusedTokens = 0;        // … dont ceux qu'il avait déjà lus à la réponse précédente
        int writtenTokens = 0;       // tokens écrits par le modèle
        int modelCalls = 0;          // passages dans le modèle
        int vocabulary = 0;          // taille du vocabulaire
        float millis = 0.0f;         // durée de l'échange, outils compris
        float temperature = 0.0f;    // réglages du tirage
        float topP = 0.0f;
        std::vector<WebTraceStep> steps;
    };

    // Ce que le serveur demande au reste du programme. Les méthodes sont appelées
    // depuis la tâche du serveur web : elles doivent rendre des copies.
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

        // Les réglages en vigueur, et la phrase qui annonce la prochaine sonnerie du
        // réveil (« Prochaine sonnerie : demain à 07:00 »).
        virtual void Settings(WebSettings& settings, std::string& alarmHint) = 0;

        // Demande à appliquer ces réglages. Les valeurs sont déjà contrôlées par le
        // serveur (bornes, nom acceptable). L'application peut être différée d'une
        // seconde : Settings() doit rendre dès maintenant les nouvelles valeurs.
        virtual void Change(const WebSettings& settings) = 0;

        // Où en est le Wi-Fi.
        virtual void Wifi(WebWifi& wifi) = 0;

        // Les réseaux à portée. La recherche dure deux à trois secondes.
        virtual void Networks(std::vector<WebNetwork>& networks) = 0;

        // Demande à la carte de rejoindre ce réseau. Le résultat se lit ensuite dans
        // Wifi().attempt. LE MOT DE PASSE NE DOIT JAMAIS ÊTRE ÉCRIT DANS UN LOG.
        virtual void Connect(const std::string& network, const std::string& password) = 0;

        // La page a montré à l'utilisateur que la connexion a réussi : la carte peut
        // fermer son propre réseau sans attendre davantage.
        virtual void ResultSeen() = 0;

        // Donne à la carte l'heure du navigateur : secondes depuis 1970 (heure
        // universelle) et décalage du lieu. Elle ne s'en sert que si elle n'a pas l'heure.
        virtual void SetTime(uint32_t epochSeconds, int utcOffsetSeconds) = 0;

        // Dépose un message à montrer sur l'écran de la carte.
        //   state : vide pour un mot écrit à la main ; « ok », « echec » ou « info » pour
        //           l'annonce d'un programme ;
        //   detail : une ligne de précision sous une annonce (peut être vide) ;
        //   drawing : un mot DESSINÉ, sous forme de traits (vide sinon). "text" est alors
        //             sa légende, et peut être vide.
        // "waiting" reçoit le nombre de messages non lus après l'appel.
        virtual WebMessageResult PostMessage(const std::string& text, const std::string& detail,
                                             const std::string& state, const std::string& drawing,
                                             int& waiting) = 0;

        // La mémoire de la carte, relevée par le programme toutes les dix secondes.
        virtual void Health(WebHealth& health) = 0;

        // Le nombre de messages non lus, et le nombre que la carte accepte de garder.
        virtual void Messages(int& waiting, int& capacity) = 0;

        // « Sous le capot » : le numéro du dernier relevé (pour savoir s'il a changé sans
        // le recopier), le relevé lui-même, et une demande à poser au modèle (« meteo »,
        // « parapluie »…). Ask rend false si l'intention est inconnue ou la carte occupée.
        virtual uint32_t TraceNumber() = 0;
        virtual void Trace(WebTrace& trace) = 0;
        virtual bool Ask(const std::string& intent) = 0;

        // Les rappels à heure fixe : la liste entière, et le remplacement de l'un d'eux
        // (numéro à partir de 0). SetReminder rend false si le numéro n'existe pas ou si
        // le texte est trop long.
        virtual void Reminders(std::vector<WebReminder>& reminders) = 0;
        virtual bool SetReminder(int index, const WebReminder& reminder) = 0;

        // La liaison avec Kiwibi, le service qui permet de suivre la carte et de lui écrire
        // de partout : "configured" = un code a été donné, "connected" = la liaison marche,
        // "lastError" = pourquoi la carte n'a pas pu joindre Kiwibi depuis sa dernière liaison
        // (« wifi_password »…), vide sinon ; "errorCount" = combien de fois.
        virtual void Kiwibi(bool& configured, bool& connected, std::string& lastError, unsigned& errorCount) = 0;
        // Donne à la carte son code de connexion ; vide pour l'oublier. false : code
        // incorrect. LE CODE CONTIENT UNE CLÉ : il n'est jamais relu ni écrit dans un log.
        virtual bool ConnectKiwibi(const std::string& code) = 0;

        // Redémarrer la carte, l'arrêter, créer ou supprimer son propre réseau. La demande
        // est seulement notée : la carte l'exécute dans la seconde, après avoir répondu.
        virtual void Board(WebBoardAction action) = 0;
    };

    class WebServer
    {
    public:
        // Démarre le serveur sur le port 80. À appeler une fois le Wi-Fi connecté.
        // "source" doit vivre aussi longtemps que le serveur. Sans effet s'il tourne déjà.
        bool Start(IWebSource& source);

        bool Running() const { return server_ != nullptr; }

        // true : la carte est le seul point de passage de son réseau (elle l'a créé).
        // Toute adresse inconnue est alors renvoyée vers la page : c'est ce qui la fait
        // s'ouvrir toute seule sur le téléphone qui rejoint ce réseau. false : une
        // adresse inconnue reçoit l'erreur habituelle.
        void SetCaptive(bool captive);

        // Le canal permanent (« /ws », un websocket). Une page ouverte y reste branchée,
        // et la carte lui POUSSE ce qui change, au lieu d'attendre qu'elle redemande :
        // les mesures, les réglages, les messages en attente, l'état du Wi-Fi, et chaque
        // nouveau point des courbes. (En .NET, c'est le rôle de SignalR.)
        //
        // Publish est à appeler régulièrement (une fois par seconde) par le programme. Elle
        // ne fait que réveiller la tâche du serveur, qui compare chaque sujet à ce qu'elle
        // a envoyé la dernière fois et n'envoie que ce qui a changé. Sans page branchée,
        // elle ne coûte presque rien. Elle ne bloque pas.
        void Publish();

    private:
        void* server_ = nullptr;         // httpd_handle_t, gardé opaque pour ne pas imposer son en-tête
        IWebSource* source_ = nullptr;
    };

} // namespace companion::web
