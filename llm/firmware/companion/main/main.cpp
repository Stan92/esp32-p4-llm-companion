// ============================================================================
// main.cpp — Point d'entrée du compagnon (modules 3 et 3 bis)
// ============================================================================
// Ce programme :
//   1. affiche les informations de la puce et la mémoire libre ;
//   2. démarre l'écran et crée la FILE DE DEMANDES ;
//   3. lance une tâche dédiée au LLM sur le second cœur ;
//   4. dans cette tâche, charge le modèle, fait le contrôle de démarrage (26 entrées
//      de référence, vitesses), puis attend les demandes dans la file ;
//   5. chaque appui sur une tuile dépose une demande ; la tâche du LLM la lit,
//      génère la phrase, remplace les marqueurs et l'affiche.
//
//      doigt → tuile (tâche LVGL) → file → tâche du LLM → écran
//
// Les lignes « LLM|... » sont faites pour être comparées à la sortie du moteur
// C# (même entrée, température 0 : la réponse doit être identique).
// Les lignes « TUILE|... » donnent le temps entre le dépôt d'une demande et l'affichage.
//
// Les logs s'affichent avec : idf.py -p COM6 monitor   (quitter : Ctrl+])
// ============================================================================

#include <memory>   // std::unique_ptr, std::make_unique
#include <mutex>    // std::mutex, std::lock_guard : un verrou entre deux tâches (≈ lock en C#)
#include <optional> // std::optional
#include <algorithm> // std::min, std::max, std::clamp
#include <cmath>    // std::lround : arrondir au plus proche
#include <cstring>  // strlcpy
#include <ctime>    // time() : la date en secondes depuis 1970
#include <string>
#include <string_view>

#include "esp_chip_info.h"     // esp_chip_info() : informations sur la puce
#include "esp_heap_caps.h"     // heap_caps_get_free_size() : mémoire libre
#include "esp_log.h"           // ESP_LOGI / ESP_LOGW / ESP_LOGE : les logs
#include "esp_random.h"        // esp_random() : le générateur de nombres aléatoires de la puce
#include "esp_mac.h"           // esp_efuse_mac_get_default() : l'identifiant matériel de la carte
#include "esp_timer.h"         // esp_timer_get_time()
#include "esp_sleep.h"         // esp_deep_sleep_start() : le sommeil profond, pour l'arrêt
#include "esp_system.h"        // esp_restart() : redémarrer la carte
#include "esp_wifi.h"          // esp_wifi_stop() : couper la radio avant l'arrêt
#include "driver/gpio.h"       // gpio_hold_en() : figer une broche pendant le sommeil profond
#include "esp_rom_gpio.h"      // esp_rom_gpio_connect_out_signal() : rendre une broche au pilotage direct
#include "soc/gpio_sig_map.h"  // SIG_GPIO_OUT_IDX : le « signal » du pilotage direct
#include "mdns.h"              // mDNS : donner à la carte un nom en « .local » sur le réseau
#include "freertos/FreeRTOS.h" // FreeRTOS : le mini système d'exploitation
#include "freertos/queue.h"    // files : xQueueCreate, xQueueSend, xQueueReceive
#include "freertos/task.h"     // tâches et vTaskDelay()
#include "esp_app_desc.h"      // esp_app_get_description : la version du programme
#include "nvs.h"               // nvs_open, nvs_get_u8, nvs_set_u8 : lire et écrire une valeur
#include "nvs_flash.h"        // nvs_flash_init() : la mémoire permanente clé → valeur
#include "bsp/esp-bsp.h"       // bsp_i2c_get_handle() : le bus I2C de la carte
#include "driver/i2c_master.h" // i2c_master_transmit_receive() : parler à un appareil du bus

#include "AgentRuntime.h"      // Composant "agents" : la boucle « appel d'outil → résultat »
#include "CompanionScreen.h"   // Composant "ui" (dossier components/ui)
#include "QrMatrix.h"          // Composant "ui" : un code QR en grille de cases, pour la page web
#include "ITool.h"             // Composant "agents" : l'interface des outils, et les faux outils
#include "MarkerFormatter.h"   // Composant "agents" : remplace <TEMP> par « 22 degrés »
#include "LlmEngine.h"         // Composant "llm" (dossier components/llm)
#include "ParallelRunner.h"
#include "ForecastTools.h"     // Composant "tools" : get_forecast et get_rain, branchés sur les prévisions
#include "WeatherTool.h"       // Composant "tools" : l'outil get_weather, branché sur la vraie météo
#include "EnvironmentTool.h"   // Composant "tools" : l'outil read_environment, branché sur le capteur
#include "PressureTool.h"      // Composant "tools" : l'outil get_pressure, branché sur le baromètre
#include "SoundService.h"       // Composant "audio" : les sons du haut-parleur
#include "AirAlertPolicy.h"     // Composant "sensors" : quand prévenir sans qu'on le demande
#include "WindowWatch.h"        // Composant "sensors" : la fenêtre est-elle restée ouverte ?
#include "Axp2101.h"            // Composant "sensors" : la puce d'énergie (USB, batterie)
#include "PowerStatus.h"        // Composant "sensors" : ce que dit cette puce, en clair
#include "MotionSensor.h"       // Composant "sensors" : le détecteur de mouvement infrarouge
#include "kiwibi/Client.h"     // Composant "kiwibi" : la liaison chiffrée avec le service Kiwibi
#include "WebServer.h"          // Composant "web" : la page web de la carte
#include "CaptiveDns.h"         // Composant "web" : le serveur de noms du réseau créé par la carte
#include "AlarmClock.h"
#include "NightRange.h"         // Composant "tools" : le réveil (quand sonner, quand se taire)
#include "Drawing.h"            // Composant "tools" : la lecture d'un dessin envoyé par la page web
#include "MessageQueue.h"       // Composant "tools" : la file des messages reçus par la page web
#include "ReminderList.h"       // Composant "tools" : les rappels à heure fixe
#include "EnvironmentHistory.h" // Composant "sensors" : les mesures des dernières 24 heures
#include "EnvironmentService.h" // Composant "sensors" : le capteur BME680, mesuré régulièrement
#include "HistoryStore.h"       // Composant "sensors" : le journal des mesures gardé en flash
#include "PartitionStorage.h"   // Composant "sensors" : la partition où ce journal est écrit
#include "RealTools.h"         // Composant "tools" : les outils du Pomodoro
#include "Profiler.h"
#include "Camera.h"            // Composant "vision" : la caméra, en images grises
#include "QrScanner.h"         // Composant "vision" : lecture d'un code QR dans une image
#include "WifiService.h"       // Composant "wifi" : la connexion au réseau
#include "ClockService.h"      // Composant "wifi" : la date et l'heure, par Internet
#include "QuoteService.h"      // Composant "wifi" : la réserve de citations du jour
#include "QuantizedOps.h"

using companion::agents::AgentAnswer;
using companion::agents::AgentRuntime;
using companion::agents::FakeTool;
using companion::agents::ITool;
using companion::agents::MarkerFormatter;
using companion::llm::BufferLocation;
using companion::ui::Face;
using companion::llm::GenerationStats;
using companion::llm::LlmEngine;
using companion::llm::WeightsLocation;

// Défini dans cache_workaround.c (fichier C, d'où extern "C") : le réglage du cache de
// données, 0 quand le contournement du défaut matériel est en place.
extern "C" uint32_t companion_cache_dcache_strategy(void);

// Préfixe affiché devant chaque ligne de log de ce fichier.
static const char* TAG = "companion";

// L'écran du compagnon. Variable globale du fichier : elle vit aussi longtemps que le
// programme et elle est partagée par app_main et par la tâche du LLM.
static companion::ui::CompanionScreen ecran;

// true : au démarrage, faire répondre le modèle aux entrées de référence (une vingtaine de
// secondes, les phrases défilent à l'écran). C'est le contrôle de non-régression : les lignes
// AGENT|, MARQUEURS| et MESURE| des logs, à comparer au PC. À mettre à true pour ce contrôle.
// false (usage normal) : les tuiles sont utilisables dès que le modèle est chargé.
static constexpr bool kControleAuDemarrage = false;

// true : après le contrôle, mesurer la fluidité (étape 8 du module 3 bis, 25 secondes de plus) :
// vitesse du modèle selon ce que fait l'écran, et images par seconde de l'animation.
static constexpr bool kMesureFluidite = false;

// Durée d'affichage de chaque réponse à l'écran pendant le contrôle, en millisecondes.
// 0 : les réponses défilent sans pause. (Ce temps n'entre pas dans les mesures de vitesse.)
static constexpr int kPauseAffichageMs = 0;

// ---------------------------------------------------------------------------
// La file de demandes : le lien entre l'interface et le LLM.
// ---------------------------------------------------------------------------
// Une file FreeRTOS ≈ un Channel<T> ou une BlockingCollection<T> en C# : une tâche y
// dépose des éléments, une autre les retire, et celle qui retire DORT tant que la file
// est vide (elle ne consomme aucun temps de calcul).
//
// Différence importante avec le C# : la file COPIE ses éléments octet par octet. Elle ne
// peut donc pas transporter une std::string (qui contient un pointeur vers son texte) :
// il faut une structure de taille fixe.
//
// Ici une demande est très simple : le NUMÉRO de la tuile touchée. C'est la tâche du LLM qui
// décide ensuite quoi demander au modèle (la tuile « Pomodoro » lance ou arrête selon qu'un
// Pomodoro est en cours : cet état n'appartient qu'à la tâche du LLM, d'où ce partage).
struct Demande
{
    int tuile;                  // numéro de la tuile, ou kDemandeAccueil
    int64_t instantMicros;      // heure du dépôt (esp_timer_get_time), pour mesurer l'attente
};

// Demande déposée par app_main au démarrage : le premier mot du compagnon.
static constexpr int kDemandeAccueil = -1;

// Demande déposée par le bouton « Wi-Fi » : ouvrir l'écran de visée pour lire un code QR.
static constexpr int kDemandeWifi = -2;

// Numéro passé à la fonction du bouton « Annuler » de l'écran de visée.
static constexpr int kBoutonAnnuler = -3;

// Numéro du bouton « Oublier » du même écran : effacer le réseau enregistré.
static constexpr int kBoutonOublier = -4;

// Numéro de la demande « on a touché l'horloge de veille, ou refermé les courbes ».
static constexpr int kDemandeReveil = -5;

// Le bouton « Fermer » du panneau des réglages.
static constexpr int kDemandeReglages = -6;

// Le réveil : on a touché l'heure de la barre d'état (ouvrir le panneau), changé une valeur
// du panneau, refermé le panneau ; puis les deux boutons de l'écran de sonnerie.
// (Numéros à partir de -21 : -10 sert déjà à dire « aucune tuile ».)
static constexpr int kDemandeAlarmeOuvrir = -21;
static constexpr int kDemandeAlarmeChange = -22;
static constexpr int kDemandeAlarmeFermer = -23;
static constexpr int kDemandeAlarmeArret = -24;
static constexpr int kDemandeAlarmeReport = -25;

// Les messages envoyés à la carte : un message vient d'arriver ; on a touché « Vu ».
static constexpr int kDemandeMessageArrive = -31;
static constexpr int kDemandeMessageVu = -32;

// La page « sous le capot » pose une demande au modèle (laquelle : voir intentionCapot).
static constexpr int kDemandeCapot = -41;

// Un cas du contrôle de démarrage : la demande à donner au modèle, et ce que les FAUX outils
// rendront s'il les appelle. (Les tuiles, elles, n'utilisent que de vrais outils.)
struct Scenario
{
    const char* demande;   // « <intent=sortie> » ou « <intent=pomodoro_start;min=25> »
    const char* meteo;     // ce que rendra get_weather
    const char* air;       // ce que rendra read_environment
    const char* autre;     // ce que rendront les autres faux outils
};

// ---------------------------------------------------------------------------
// Les faux outils : ils rendent le texte qu'on leur donne.
// ---------------------------------------------------------------------------
// Ils ne servent plus qu'au contrôle de démarrage, qui a besoin de valeurs connues
// d'avance pour être comparé au PC. Les tuiles utilisent les vrais (kOutilsReels).
// L'orchestrateur ne voit pas la différence : il ne connaît que l'interface ITool.
static FakeTool outilMeteo("get_weather", "ok");
static FakeTool outilAir("read_environment", "ok");
static FakeTool outilPomodoroDebut("start_pomodoro", "ok");
static FakeTool outilPomodoroFin("stop_pomodoro", "ok");
static FakeTool outilPrevision("get_forecast", "ok");
static FakeTool outilPluie("get_rain", "ok");
static FakeTool outilPression("get_pressure", "ok");

// Le tableau donné à l'orchestrateur : des pointeurs vers l'INTERFACE.
static ITool* const kOutils[] = {
    &outilMeteo, &outilAir, &outilPomodoroDebut, &outilPomodoroFin,
    &outilPrevision, &outilPluie, &outilPression,
};

// ---------------------------------------------------------------------------
// Les vrais outils (module 5, seconde partie).
// ---------------------------------------------------------------------------
// true : essai automatique du Pomodoro au démarrage, avec des « minutes » de 1 seconde.
// À laisser à false en temps normal.
static constexpr bool kEssaiOutils = false;

// true : essai de la caméra au démarrage (quelques images, résultat dans les logs).
static constexpr bool kEssaiCamera = false;

// true : au démarrage, demande son identité au capteur BME680 (pour vérifier le branchement),
// puis écrit CHAQUE mesure dans les logs (lignes « CAPTEUR| ») au lieu d'une par minute.
static constexpr bool kEssaiCapteur = false;

// true : joue les sons de la carte au démarrage, à trois secondes d'intervalle, pour
// les écouter sans attendre la fin d'un Pomodoro.
static constexpr bool kEssaiSon = false;

// Les sons : fin de Pomodoro, alerte sur l'air.
static companion::audio::SoundService sons;

// La caméra de la carte. Elle n'est mise en route que lorsqu'on en a besoin.
static companion::vision::Camera camera;

// true : essai du Wi-Fi au démarrage (compte les réseaux visibles, sans se connecter).
static constexpr bool kEssaiWifi = false;

// true : ouvre l'écran de visée tout seul au démarrage, pour l'essayer sans toucher l'écran.
static constexpr bool kEssaiVisee = false;

// true : demande la météo deux fois au démarrage (il faut un réseau Wi-Fi enregistré).
static constexpr bool kEssaiMeteo = false;

// true : la carte photographie ses écrans l'un après l'autre et les envoie par le port
// série (voir CapturerEcrans ; côté PC : tools\captures_ecran.py). Il faut un réseau Wi-Fi
// enregistré. Les courbes photographiées sont les vraies : la carte relit son journal comme
// d'habitude, et les copies commencent dès qu'elle a l'heure, une mesure du capteur et
// kCapturesMesures mesures dans l'historique. Avec un journal déjà rempli, c'est dans la
// minute qui suit le démarrage ; sur une carte neuve, il faut attendre une heure.
static constexpr bool kEssaiCaptures = false;

// true : essai du bonjour et du bonsoir sans attendre la bonne heure. Une minute de calme
// devant le détecteur suffit pour compter comme une arrivée, la carte salue à chaque
// arrivée (et non une fois par jour), et l'heure ne compte plus : « bonjour » pendant les
// minutes paires, « bonsoir » pendant les minutes impaires.
static constexpr bool kEssaiSalutations = false;

// true : au démarrage, la carte montre l'une après l'autre les douze scènes météo (six
// ciels, de jour puis de nuit), photographie chacune et l'envoie par le port série
// (côté PC : tools\captures_ecran.py). Aucun réseau n'est nécessaire.
static constexpr bool kEssaiScenes = false;

// Essai du visage : au démarrage, la carte montre ses expressions, ses humeurs et ses décors
// l'un après l'autre et en envoie une copie d'écran par le port série (à recevoir avec
// tools\captures_ecran.py). À false en temps normal.
static constexpr bool kEssaiVisages = false;
static constexpr int kCapturesMesures = 12;   // une heure de mesures, à une toutes les 5 minutes

// Durée maximale de la visée : au-delà, la caméra s'arrête et l'écran normal revient.
static constexpr int kViseeMaxMs = kEssaiVisee ? 10 * 1000 : 60 * 1000;

// Levé par le bouton « Annuler » (tâche LVGL), lu par la boucle de visée (tâche du LLM).
// std::atomic : une variable que deux tâches peuvent lire et écrire sans verrou.
static std::atomic<bool> viseeAnnulee{false};

// Levé par le bouton « Oublier » : en sortant de la visée, effacer le réseau enregistré.
static std::atomic<bool> oubliDemande{false};

// La connexion Wi-Fi (par l'ESP32-C6 de la carte).
static companion::wifi::WifiService reseau;

// true une fois la liaison avec la puce Wi-Fi établie. Écrit par la tâche de démarrage du
// Wi-Fi, lu par celle du LLM : std::atomic évite toute lecture « à moitié écrite ».
static std::atomic<bool> wifiPret{false};

// true quand la tâche de démarrage du Wi-Fi a fini (connectée ou non). Tant que c'est
// false, personne d'autre ne doit toucher au service Wi-Fi.
static std::atomic<bool> wifiDemarre{false};

// ---------------------------------------------------------------------------
// Le Wi-Fi se met en route EN ARRIÈRE-PLAN, dans sa propre tâche : établir la liaison avec
// la puce radio prend 3 secondes, et se reconnecter au réseau enregistré 6 à 15 de plus.
// Pendant ce temps, la tâche du LLM charge le modèle et affiche les tuiles : la carte est
// utilisable tout de suite, et l'icône du Wi-Fi passe au vert quand la connexion arrive.
// (≈ un Task.Run au démarrage d'une application, pour ne pas figer l'interface.)
// ---------------------------------------------------------------------------
static void TacheWifi(void* /*parametre inutilise*/)
{
    const bool pret = reseau.Init();
    wifiPret.store(pret);
    if (pret)
    {
        kiwibi::WatchConnection();   // avant la connexion : Kiwibi saura pourquoi la carte n'a pas pu le joindre
    }
    if (!pret)
    {
        ESP_LOGW(TAG, "Wi-Fi indisponible");
    }
    else if (reseau.HasSaved())
    {
        // Un réseau est connu depuis une visée précédente : s'y reconnecter (15 s au plus).
        const companion::wifi::WifiState etat = reseau.ConnectSaved(15000);
        printf("WIFI|reseau enregistre|%s\n", companion::wifi::WifiService::Describe(etat));
    }

    wifiDemarre.store(true);
    vTaskDelete(nullptr);   // une tâche FreeRTOS ne doit jamais « retourner » : elle se supprime
}

// Le lecteur de codes QR. Ses tampons sont alloués à la première visée.
static companion::vision::QrScanner lecteurQr;

// Durée d'une « minute » du Pomodoro, en secondes.
static constexpr int kSecondesParMinute = kEssaiOutils ? 1 : 60;

// Durée du Pomodoro lancé par la tuile, en minutes.
static constexpr int kPomodoroMinutes = 25;

// Le service du Pomodoro : il garde l'état et compte le temps. Seule la tâche du LLM s'en sert.
static companion::tools::PomodoroService pomodoro(kSecondesParMinute);

// Les outils : de fines enveloppes autour des services (voir RealTools.h).
static companion::tools::StartPomodoroTool vraiPomodoroDebut(pomodoro);
static companion::tools::StopPomodoroTool vraiPomodoroFin(pomodoro);

// Les citations montrées sous l'horloge de veille : une réserve renouvelée chaque jour.
static companion::wifi::QuoteService citations;

// La météo réelle (position par l'adresse IP, puis Open-Meteo) et son outil.
static companion::wifi::WeatherService meteo;
static companion::tools::WeatherTool vraiMeteo(meteo);
static companion::tools::ForecastTool vraiPrevision(meteo);   // get_forecast : demain
static companion::tools::RainTool vraiPluie(meteo);           // get_rain : le risque de pluie

// Le capteur d'ambiance BME680 (température, humidité, qualité de l'air) et son outil.
static companion::sensors::EnvironmentService ambiance;
// false : le capteur n'a pas répondu au démarrage (il n'est pas branché). La carte
// fonctionne quand même : les tuiles Air et Courbes sont alors hors service, la phrase
// d'accueil est écrite par le code et la page web le signale.
static bool capteurPresent = false;
static bool mesureConnue = false;   // true dès que le capteur a donné une première mesure
static companion::tools::EnvironmentTool vraiAir(ambiance);
static companion::tools::PressureTool vraiPression(ambiance);   // get_pressure : le baromètre

// Le détecteur de mouvement infrarouge (type AM312), facultatif. Il se branche sur le
// connecteur à broches de la carte : alimentation sur la broche 1 (3,3 volts), masse sur
// la broche 3, signal sur la broche 9, qui est le GPIO2. Sans détecteur, la broche reste
// à l'état bas et la carte ne voit jamais de mouvement.
//
// Son rôle : tant que quelqu'un bouge devant lui, l'écran ne s'endort pas ; s'il dort, un
// mouvement le rallume (réglage « Réveil au mouvement »). Un mouvement n'est pas une
// demande : l'horloge de veille apparaît quand même, mais à pleine luminosité.
static constexpr int kBrocheMouvement = 2;
static companion::sensors::MotionSensor mouvement;

// Pendant la première minute, le détecteur se stabilise et se déclenche tout seul : ce
// qu'il dit n'est pas écouté.
static constexpr int64_t kMouvementStabilisationUs = 60 * 1000000LL;

// L'instant du dernier mouvement vu, en microsecondes depuis le démarrage ; -1 = aucun.
static int64_t dernierMouvementUs = -1;

// Le bonjour du matin et le bonsoir. La carte salue quand elle voit quelqu'un ARRIVER,
// c'est-à-dire bouger après un long calme, et que l'heure s'y prête :
//   - de 5 h à 11 h : « Bonjour ! », puis le modèle dit le temps qu'il fait et conseille
//     pour la sortie (demande « sortie », outil get_weather) ;
//   - de 18 h à 23 h : « Bonsoir ! », puis le modèle annonce le temps de demain (demande
//     « prevision », outil get_forecast).
// Une seule fois par matin et par soir : le jour du dernier salut est gardé en mémoire
// permanente, pour qu'un redémarrage ne fasse pas saluer deux fois. Il faut le Wi-Fi :
// sans lui la carte ne connaît ni l'heure ni la météo.
static constexpr int kBonjourDe = 5;    // heures locales, borne haute exclue
static constexpr int kBonjourA = 11;
static constexpr int kBonsoirDe = 18;
static constexpr int kBonsoirA = 23;

// Le calme qui doit précéder un mouvement pour qu'il compte comme une arrivée.
static constexpr int64_t kAbsenceAvantArriveeUs = (kEssaiSalutations ? 60 : 20 * 60) * 1000000LL;

static bool arriveeVue = false;      // une arrivée vient d'être vue, pas encore examinée
static int32_t jourDuBonjour = -1;   // numéro du jour du dernier bonjour ; clé greet_am
static int32_t jourDuBonsoir = -1;   // idem pour le bonsoir ; clé greet_pm

// L'historique des mesures, pour les courbes : une mesure toutes les 5 minutes (toutes les
// 10 secondes pendant l'essai du capteur). Il vit en mémoire vive.
static companion::sensors::EnvironmentHistory historique;
static constexpr int kHistoriquePeriodeSecondes = kEssaiCapteur ? 10 : 5 * 60;

// Le journal des mesures : chaque mesure de l'historique est aussi écrite dans la partition
// "history" de la flash. Au démarrage, la carte y relit les dernières pour retrouver ses
// courbes ; le PC peut y lire plusieurs semaines de mesures (tools\historique.py).
// Pendant l'essai à une mesure toutes les 10 secondes, le journal reste fermé : ces
// mesures rapprochées fausseraient la lecture des vraies.
static constexpr bool kHistoriqueEnFlash = !kEssaiCapteur;
static companion::sensors::PartitionStorage partitionHistorique("history");
static companion::sensors::HistoryStore journalMesures(partitionHistorique);
static bool journalOuvert = false;

// ---------------------------------------------------------------------------
// La page web de la carte
// ---------------------------------------------------------------------------
// Le serveur web a sa propre tâche. Il lit des données que la tâche principale modifie :
// l'historique, le journal, les mesures du moment. Deux verrous l'empêchent de lire une
// donnée à moitié écrite (≈ lock (objet) { … } en C# ; std::lock_guard prend le verrou à
// sa création et le rend à la fin du bloc, même en cas de sortie anticipée).
//   - verrouEtat   : l'historique en mémoire vive et l'état montré par la page ;
//   - verrouJournal : le journal en flash, dont la lecture complète prend plus de temps.
static std::mutex verrouEtat;
static std::mutex verrouJournal;
static companion::web::WebStatus etatWeb;   // les mesures du moment, recopiées pour la page
static companion::web::WebSettings reglagesWeb;   // les réglages en vigueur, recopiés pour la page
static companion::web::WebHealth santeWeb;        // la mémoire de la carte, relevée toutes les dix secondes
// Un changement de réglages demandé par la page, en attente d'être appliqué par la tâche
// principale (std::optional ≈ un type « nullable » : vide tant qu'il n'y a rien à faire).
static std::optional<companion::web::WebSettings> changementWeb;

// Le nom de la carte, qui est aussi son adresse sur le réseau (nom.local). On peut le
// choisir depuis la page web ; il est alors gardé en mémoire permanente. Vide = le nom
// d'origine.
static std::string nomCarte;

// ---------------------------------------------------------------------------
// Le point d'accès. Quand la carte n'a aucun réseau Wi-Fi où se connecter, elle crée le
// sien : un téléphone le rejoint, ouvre la page web de la carte, et peut de là lui donner
// le Wi-Fi de la maison. Dès que la carte est connectée quelque part, son réseau disparaît.
// ---------------------------------------------------------------------------
static bool pointAccesActif = false;   // tâche principale seulement
// true : le réseau de la carte a été demandé par la page web, et reste en place même si
// la carte est connectée ailleurs. Oublié au redémarrage. Tâche principale seulement.
static bool pointAccesForce = false;
// Ce que la page web vient de demander pour ce réseau : 1 le créer, 0 le supprimer,
// -1 rien. Écrit par la tâche du serveur web, repris par la tâche principale.
static std::atomic<int> pointAccesDemande{-1};
// La page web a demandé un redémarrage (1) ou un arrêt (2) ; 0 = rien.
static std::atomic<int> alimentationDemandee{0};

// Le mot de passe de ce réseau : dix caractères tirés au hasard à la première création,
// gardés en mémoire permanente, différents sur chaque carte. Il s'affiche à l'écran (en
// code QR et en clair) mais ne va JAMAIS dans un log.
static std::string motDePassePointAcces;

// Ce que la page web a demandé, en attente d'être traité par la tâche principale, et
// l'état du Wi-Fi qu'elle peut lire. Protégés par verrouEtat.
struct DemandeWifiWeb
{
    std::string nom;
    std::string motDePasse;
};
struct HeureWeb
{
    uint32_t secondes = 0;   // depuis 1970, heure universelle
    int decalage = 0;        // celui du lieu, en secondes
};
static std::optional<DemandeWifiWeb> wifiWeb;
static std::optional<HeureWeb> heureWeb;
// true : la page a montré « La carte est connectée ». Écrit par la tâche du serveur web,
// lu par la tâche principale : d'où std::atomic.
static std::atomic<bool> resultatVu{false};
static companion::web::WebWifi etatWifiWeb;

// ---------------------------------------------------------------------------
// Les messages envoyés à la carte par sa page web : un mot écrit à la main, ou l'annonce
// d'un programme. Ils attendent ici d'être lus, un par un (voir MessageQueue.h).
// La file est écrite par la tâche du serveur web (un message arrive) et par la tâche
// principale (« Vu ») : chaque accès se fait sous verrouMessages.
// ---------------------------------------------------------------------------
static std::mutex verrouMessages;
static companion::tools::MessageQueue messages;
static constexpr size_t kMessageCaracteres = 120;   // longueur maximale d'un message
static constexpr size_t kPrecisionCaracteres = 60;  // ... et de la précision d'une annonce
static constexpr size_t kLegendeCaracteres = 60;    // ... et de la légende d'un dessin

// Le nom d'origine : « compagnon- » suivi de la fin de l'identifiant matériel de la
// carte, écrit en usine et différent pour chacune. Deux cartes sur le même réseau portent
// ainsi deux noms différents, toujours les mêmes.
static std::string NomCarte()
{
    if (!nomCarte.empty())
    {
        return nomCarte;
    }

    uint8_t identifiant[6] = {};
    esp_efuse_mac_get_default(identifiant);
    char nom[24];
    snprintf(nom, sizeof(nom), "compagnon-%02x%02x", identifiant[4], identifiant[5]);
    return nom;
}

// Au démarrage : relit le nom choisi, s'il y en a un.
static void ChargerNomCarte()
{
    nvs_handle_t memoire;
    if (nvs_open("companion", NVS_READONLY, &memoire) == ESP_OK)
    {
        char nom[40] = "";
        size_t taille = sizeof(nom);
        if (nvs_get_str(memoire, "web_name", nom, &taille) == ESP_OK)
        {
            nomCarte = nom;
        }

        nvs_close(memoire);
    }
}

// Ce que le serveur web demande au programme : des COPIES, prises sous verrou.
class SourceWeb : public companion::web::IWebSource
{
public:
    void Status(companion::web::WebStatus& status) override
    {
        std::lock_guard<std::mutex> verrou(verrouEtat);
        status = etatWeb;
    }

    int Recent(std::span<companion::sensors::HistorySample> destination) override
    {
        std::lock_guard<std::mutex> verrou(verrouEtat);
        const int nombre = std::min<int>(historique.Count(), static_cast<int>(destination.size()));
        // Les plus récentes, de la plus ancienne à la plus récente.
        const int premiere = historique.Count() - nombre;
        for (int i = 0; i < nombre; i++)
        {
            destination[static_cast<size_t>(i)] = historique.At(premiere + i);
        }

        return nombre;
    }

    int Journal(std::span<companion::sensors::HistorySample> destination) override
    {
        std::lock_guard<std::mutex> verrou(verrouJournal);
        return journalOuvert ? journalMesures.ReadLast(destination) : 0;
    }

    int JournalCapacity() const override { return journalMesures.Capacity(); }

    // Les réglages et le réveil : ces deux méthodes sont écrites plus bas, après les
    // objets dont elles ont besoin.
    void Settings(companion::web::WebSettings& settings, std::string& alarmHint) override;
    void Change(const companion::web::WebSettings& settings) override;

    void Wifi(companion::web::WebWifi& wifi) override
    {
        std::lock_guard<std::mutex> verrou(verrouEtat);
        wifi = etatWifiWeb;
    }

    // « Sous le capot » : écrites plus bas, avec le relevé.
    uint32_t TraceNumber() override;
    void Trace(companion::web::WebTrace& trace) override;
    bool Ask(const std::string& intent) override;
    void Board(companion::web::WebBoardAction action) override;
    void Kiwibi(bool& configured, bool& connected, std::string& lastError, unsigned& errorCount) override;
    bool ConnectKiwibi(const std::string& code) override;
    void Reminders(std::vector<companion::web::WebReminder>& reminders) override;
    bool SetReminder(int index, const companion::web::WebReminder& reminder) override;

    // La recherche des réseaux se fait ici même, dans la tâche du serveur web : elle
    // dure deux à trois secondes, que la tâche principale n'a pas à attendre.
    void Networks(std::vector<companion::web::WebNetwork>& networks) override
    {
        std::vector<companion::wifi::WifiNetwork> vus;
        reseau.Scan(vus);
        for (const companion::wifi::WifiNetwork& vu : vus)
        {
            networks.push_back({vu.ssid, vu.rssi, vu.secured});
        }
    }

    // La connexion, elle, est faite par la tâche principale (SuivrePointAcces) : on ne
    // fait que déposer la demande.
    void Connect(const std::string& network, const std::string& password) override
    {
        std::lock_guard<std::mutex> verrou(verrouEtat);
        wifiWeb = DemandeWifiWeb{network, password};
        etatWifiWeb.attempt = "en cours";
    }

    void ResultSeen() override { resultatVu.store(true); }

    void SetTime(uint32_t epochSeconds, int utcOffsetSeconds) override
    {
        std::lock_guard<std::mutex> verrou(verrouEtat);
        heureWeb = HeureWeb{epochSeconds, utcOffsetSeconds};
    }

    void Health(companion::web::WebHealth& health) override
    {
        std::lock_guard<std::mutex> verrou(verrouEtat);
        health = santeWeb;
    }

    // Les messages : écrites plus bas, après les objets dont elles ont besoin.
    companion::web::WebMessageResult PostMessage(const std::string& text, const std::string& detail,
                                                 const std::string& state, const std::string& drawing,
                                                 int& waiting) override;

    void Messages(int& waiting, int& capacity) override
    {
        std::lock_guard<std::mutex> verrou(verrouMessages);
        waiting = messages.Count();
        capacity = companion::tools::MessageQueue::kCapacity;
    }
};

static SourceWeb sourceWeb;
static companion::web::WebServer serveurWeb;
static companion::web::CaptiveDns serveurNoms;   // tourne seulement quand la carte a créé son réseau
static bool nomReseauPret = false;   // true : la carte répond aussi au nom « compagnon-xxxx.local »

// Le tableau donné à l'orchestrateur des tuiles : plus aucun faux outil. L'orchestrateur ne
// voit aucune différence entre un vrai outil et un faux : les deux sont des ITool. C'est tout
// l'intérêt de l'interface.
static ITool* const kOutilsReels[] = {
    &vraiMeteo, &vraiAir, &vraiPomodoroDebut, &vraiPomodoroFin,
    &vraiPrevision, &vraiPluie, &vraiPression,
};

// Règle ce que les faux outils rendront pour ce scénario.
static void ReglerOutils(const Scenario& scenario)
{
    outilMeteo.SetResult(scenario.meteo);
    outilAir.SetResult(scenario.air);
    // "for (x : {a, b, c})" : boucle sur une petite liste écrite sur place.
    for (FakeTool* outil : {&outilPomodoroDebut, &outilPomodoroFin, &outilPrevision, &outilPluie, &outilPression})
    {
        outil->SetResult(scenario.autre);
    }
}

// La file elle-même, créée dans app_main. QueueHandle_t est une « poignée » : un
// identifiant opaque que l'on passe aux fonctions xQueue...
static QueueHandle_t fileDemandes = nullptr;

// Nombre de demandes que la file peut garder en attente.
static constexpr int kTailleFile = 4;

// Sans aucune demande pendant ce temps, le compagnon s'endort (visage « endormi »).

// ---------------------------------------------------------------------------
// Les tuiles.
// ---------------------------------------------------------------------------
// Une tuile envoie une VRAIE demande d'agent, sans les valeurs : « <intent=sortie> ». C'est le
// modèle qui décide d'appeler get_weather pour les obtenir.
//   Pomodoro : vrai outil (la carte compte le temps).
//   Air : vrai outil (le capteur BME680). Météo : vrai outil (Internet).
//   Courbes : pas de modèle, le code dessine les mesures des dernières 24 heures.
//   Prévisions : le code dessine les prévisions d'Open-Meteo, et le modèle les commente
//   (intentions prevision et parapluie, outils get_forecast et get_rain).
//   Réglages : volume, luminosité, délai de l'horloge de veille.
enum Tuiles
{
    kTuileAir, kTuileMeteo, kTuilePrevisions, kTuilePomodoro, kTuileCourbes, kTuileReglages,
    kNombreTuiles,   // astuce classique : le dernier nom vaut le nombre d'éléments
};

// L'icône et le mot de chaque tuile, dans l'ordre de l'énumération. Accents en octets UTF-8.
static const companion::ui::TileSpec kTuiles[kNombreTuiles] = {
    {companion::ui::Icon::Air, "Air"},
    {companion::ui::Icon::Cloud, "M\xC3\xA9t\xC3\xA9o"},
    {companion::ui::Icon::Sun, "Pr\xC3\xA9visions"},
    {companion::ui::Icon::Pomodoro, "Pomodoro"},
    {companion::ui::Icon::Chart, "Courbes"},
    {companion::ui::Icon::Sliders, "R\xC3\xA9glages"},
};

// true : mesurer aussi un seul cœur et les autres emplacements mémoire (étapes 4 et 6 du module 3).
static constexpr bool kMesureComplete = false;

// true : partager le calcul avec une tâche ouvrière sur le cœur 0 (étape 6 du module 3).
//
// Historique (module 3 bis) : avec l'écran, la carte plantait par intermittence (« Load/Store
// access fault »). Le second cœur a d'abord été accusé à tort. La cause est un défaut connu de
// l'ESP32-P4 avec ESP-IDF v6.1, contourné dans cache_workaround.c : 0 plantage sur 72 démarrages.
static constexpr bool kDeuxCoeurs = true;

// false : ne pas mettre à jour l'écran pendant la démonstration (essai de stabilité).
static constexpr bool kAfficherReponses = true;

// true : chronométrer MatMul seul selon l'emplacement des poids (étape 6 du module 3).
static constexpr bool kBancMatMul = false;

// Cas de contrôle du démarrage : toutes les intentions, avec zéro, un ou deux appels d'outils
// attendus, et quelques valeurs proches des seuils. À température 0, la carte doit faire les
// mêmes choix d'outils que le C# (contrôle : option -c du banc LlmLab.Evaluation).
//  demande                                                      météo                        air                        autre
static const Scenario kCasControle[] = {
    // Actions : l'outil est toujours appelé, avec la durée de la demande en argument.
    {"<intent=pomodoro_start;min=25>",                           "ok",                        "ok",                      "pomodoros=0"},
    {"<intent=pomodoro_start;min=55>",                           "ok",                        "ok",                      "pomodoros=8"},
    {"<intent=pomodoro_stop;raison=fin>",                        "ok",                        "ok",                      "pomodoros=2;pause=5"},
    {"<intent=pomodoro_stop;raison=abandon>",                    "ok",                        "ok",                      "pomodoros=3"},
    // Lectures : un appel si la valeur manque, aucun si elle est dans la demande.
    {"<intent=meteo>",                                           "meteo=pluie;temp_ext=9",    "ok",                      "ok"},
    {"<intent=meteo;meteo=neige;temp_ext=-4>",                   "ok",                        "ok",                      "ok"},
    {"<intent=sortie>",                                          "meteo=pluie;temp_ext=9",    "ok",                      "ok"},
    {"<intent=sortie>",                                          "meteo=soleil;temp_ext=37",  "ok",                      "ok"},
    {"<intent=sortie;meteo=soleil;temp_ext=2>",                  "ok",                        "ok",                      "ok"},
    {"<intent=sortie>",                                          "meteo=nuages;temp_ext=12",  "ok",                      "ok"},
    // Le ciel dégagé de nuit : un mot de météo à part, sans soleil dans la phrase.
    {"<intent=meteo>",                                           "meteo=nuit;temp_ext=11",    "ok",                      "ok"},
    {"<intent=sortie>",                                          "meteo=nuit;temp_ext=3",     "ok",                      "ok"},
    {"<intent=air_etat>",                                        "ok",                        "temp=22;hum=45;cov=bas",  "ok"},
    {"<intent=air_etat;temp=26;hum=27;cov=haut>",                "ok",                        "ok",                      "ok"},
    {"<intent=air_conseil>",                                     "ok",                        "temp=31;hum=50;cov=haut", "ok"},
    {"<intent=air_conseil>",                                     "ok",                        "temp=22;hum=25;cov=bas",  "ok"},
    {"<intent=confort>",                                         "ok",                        "temp=30;hum=50;cov=moyen", "ok"},
    {"<intent=confort;temp=22;hum=50;cov=bas>",                  "ok",                        "ok",                      "ok"},
    // aerer : deux outils, ou un seul si l'autre moitié est déjà dans la demande, ou aucun.
    {"<intent=aerer>",                                           "meteo=pluie;temp_ext=9",    "temp=22;hum=45;cov=haut", "ok"},
    {"<intent=aerer>",                                           "meteo=soleil;temp_ext=18",  "temp=29;hum=40;cov=bas",  "ok"},
    // Pièce chaude et pas frais dehors : ouvrir ne rafraîchirait pas, le modèle doit le dire.
    {"<intent=aerer>",                                           "meteo=soleil;temp_ext=31",  "temp=29;hum=40;cov=bas",  "ok"},
    {"<intent=aerer;meteo=neige;temp_ext=-3>",                   "ok",                        "temp=21;hum=40;cov=bas",  "ok"},
    {"<intent=aerer;temp=24;hum=50;cov=haut>",                   "meteo=nuages;temp_ext=15",  "ok",                      "ok"},
    {"<intent=aerer;meteo=soleil;temp_ext=20;temp=22;hum=50;cov=bas>", "ok",                  "ok",                      "ok"},
    // Les prévisions : demain, puis le risque de pluie (trois réponses selon deux seuils).
    {"<intent=prevision>",                                       "ok",                        "ok",                      "demain=pluie;temp_min=4;temp_max=11"},
    {"<intent=prevision>",                                       "ok",                        "ok",                      "demain=soleil;temp_min=-3;temp_max=1"},
    {"<intent=prevision;demain=neige;temp_min=-6;temp_max=0>",   "ok",                        "ok",                      "ok"},
    {"<intent=parapluie>",                                       "ok",                        "ok",                      "risque=85"},
    {"<intent=parapluie>",                                       "ok",                        "ok",                      "risque=40"},
    {"<intent=parapluie;risque=5>",                              "ok",                        "ok",                      "ok"},
    // Le baromètre : la tendance de la pression, lue par l'outil ou déjà dans la demande.
    {"<intent=barometre>",                                       "ok",                        "ok",                      "tendance=baisse"},
    {"<intent=barometre>",                                       "ok",                        "ok",                      "tendance=bond"},
    {"<intent=barometre;tendance=chute>",                        "ok",                        "ok",                      "ok"},
    // Le rappel de la fenêtre restée ouverte : tout est dans la demande, aucun outil.
    {"<intent=fenetre;depuis=quart;temp=21>",                    "ok",                        "ok",                      "ok"},
    {"<intent=fenetre;depuis=demi;temp=17>",                     "ok",                        "ok",                      "ok"},
};

// Phrase affichée quand la réponse du modèle est refusée par MarkerFormatter (chiffre
// inventé, marqueur inconnu...). Mieux vaut une phrase neutre qu'une phrase fausse.
static const char* const kPhraseDeSecours = "Je n'ai pas trouv\xC3\xA9 mes mots.";

// Cas d'essai du remplacement des marqueurs (module 3 bis, étape 4) : une phrase, l'entrée
// d'où viennent les valeurs. Ils couvrent ce que les 26 réponses du modèle ne montrent pas :
// singuliers, zéro, valeurs négatives, majuscule en début de phrase, et tous les refus.
// La carte écrit son résultat ; le PC le refait en C# et compare (option -c du générateur).
struct CasMarqueur { const char* phrase; const char* entree; };
static const CasMarqueur kCasMarqueurs[] = {
    // Accords
    {"Il fait <TEMP> ici.",                      "<intent=confort;temp=0;hum=50>"},
    {"Il fait <TEMP> ici.",                      "<intent=confort;temp=1;hum=50>"},
    {"Il fait <TEMP> ici.",                      "<intent=confort;temp=2;hum=50>"},
    {"Il fait <TEMP_EXT> dehors.",               "<intent=meteo;meteo=neige;temp_ext=-1>"},
    {"Il fait <TEMP_EXT> dehors.",               "<intent=meteo;meteo=neige;temp_ext=-20>"},
    {"<TEMP> et <HUM> d'humidit\xC3\xA9.",       "<intent=air_etat;temp=22;hum=1;cov=bas>"},
    {"C'est parti pour <MIN>.",                  "<intent=pomodoro_start;min=1;pomodoros=0>"},
    {"C'est parti pour <MIN>.",                  "<intent=pomodoro_start;min=60;pomodoros=0>"},
    {"<MIN>, oui, <MIN>.",                       "<intent=pomodoro_start;min=25;pomodoros=0>"},
    {"Prends <PAUSE> de pause.",                 "<intent=pomodoro_stop;raison=fin;pomodoros=1;pause=5>"},
    {"\xC3\x87""a fait <POMODOROS> aujourd'hui.", "<intent=pomodoro_stop;raison=fin;pomodoros=1;pause=5>"},
    {"Demain, entre <TEMP_MIN> et <TEMP_MAX>.",  "<intent=prevision;demain=neige;temp_min=-2;temp_max=1>"},
    {"Risque de pluie : <RISQUE>.",              "<intent=parapluie;risque=80>"},
    {"Risque de pluie : <RISQUE>.",              "<intent=parapluie;risque=0>"},
    // Zéro, et majuscule en début de phrase
    {"Compteur du jour : <POMODOROS>.",          "<intent=pomodoro_stop;raison=abandon;pomodoros=0>"},
    {"<POMODOROS> au compteur.",                 "<intent=pomodoro_stop;raison=abandon;pomodoros=0>"},
    {"Arr\xC3\xAAt\xC3\xA9 ! <POMODOROS>.",        "<intent=pomodoro_stop;raison=abandon;pomodoros=0>"},
    {"Voil\xC3\xA0. <POMODOROS> termin\xC3\xA9.",  "<intent=pomodoro_stop;raison=abandon;pomodoros=0>"},
    // Sans marqueur
    {"Compris, j'arr\xC3\xAAte le Pomodoro.",     "<intent=pomodoro_stop;raison=abandon;pomodoros=0>"},
    // Refus
    {"Il fait 22 degr\xC3\xA9s.",                "<intent=confort;temp=22;hum=45>"},
    {"Il fait <METEO> dehors.",                  "<intent=meteo;meteo=pluie;temp_ext=9>"},
    {"Il fait <TEMP_EXT> dehors.",               "<intent=confort;temp=22;hum=45>"},
    {"Il fait <temp> ici.",                      "<intent=confort;temp=22;hum=45>"},
    {"Il fait <> ici.",                          "<intent=confort;temp=22;hum=45>"},
    {"Il fait <TEMP ici.",                       "<intent=confort;temp=22;hum=45>"},
    {"Il fait TEMP> ici.",                       "<intent=confort;temp=22;hum=45>"},
    {"Il fait <TEMP>.",                          "<intent=confort;temp=chaud>"},
    {"Il fait <TEMP>.",                          "<intent=confort;temp=12345>"},
    {"Il fait <TEMP>.",                          "<intent=confort;temp=+5>"},
    {"Il fait <TEMP>.",                          "<intent=confort;temp=-;hum=4>"},
    {"Il fait <TEMP>.",                          "intent=confort;temp=22"},
    {"Il fait <TEMP>.",                          "<intent=;temp=22>"},
    {"Il fait <TEMP>.",                          "<intent=confort;temp=>"},
    {"\xC3\x87""a fait <POMODOROS>.",              "<intent=pomodoro_stop;raison=abandon;pomodoros=-3>"},
    {"Risque de pluie : <RISQUE>.",              "<intent=parapluie;risque=-5>"},
};

// ---------------------------------------------------------------------------
// Remplace les marqueurs et écrit la ligne « MARQUEURS|entrée|phrase|phrase finale »
// (« REFUS » à la place de la phrase finale si la phrase est refusée).
// Retour : la phrase à afficher, c'est-à-dire la phrase finale ou la phrase de secours.
// ---------------------------------------------------------------------------
static std::string RemplacerMarqueurs(const char* entree, const std::string& phrase)
{
    std::string probleme;
    // std::optional : contient une chaîne, ou rien. Se teste comme un booléen.
    const std::optional<std::string> finale = MarkerFormatter::Format(phrase, entree, &probleme);

    if (!finale)
    {
        printf("MARQUEURS|%s|%s|REFUS\n", entree, phrase.c_str());
        ESP_LOGW(TAG, "Phrase refusee : %s", probleme.c_str());
        return kPhraseDeSecours;
    }

    // *finale : la chaîne contenue dans l'optional (≈ .Value sur un Nullable en C#).
    printf("MARQUEURS|%s|%s|%s\n", entree, phrase.c_str(), finale->c_str());
    return *finale;
}

// ---------------------------------------------------------------------------
// Affiche la mémoire libre.
// ---------------------------------------------------------------------------
static void LogMemoire()
{
    // MALLOC_CAP_INTERNAL : la RAM interne, rapide et précieuse.
    // MALLOC_CAP_SPIRAM   : la PSRAM externe (32 Mo).
    const size_t interne = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    const size_t psram   = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);

    ESP_LOGI(TAG, "RAM interne libre : %u Ko ; PSRAM libre : %u Ko",
             static_cast<unsigned>(interne / 1024), static_cast<unsigned>(psram / 1024));
}

// ---------------------------------------------------------------------------
// Suit la mémoire au fil du temps. Appelée une fois par seconde par la boucle :
//   - toutes les dix secondes, elle relève la mémoire pour la page web ;
//   - une fois par minute, elle l'écrit dans les logs (ligne MEMOIRE|…).
//
// Pas de ramasse-miettes ici (contrairement à .NET) : un bloc réservé reste pris tant que
// le code ne l'a pas rendu. Trois nombres décrivent la mémoire interne :
//   - libre : ce qu'il reste à l'instant ;
//   - plus bas : le minimum atteint depuis le démarrage. C'est lui qui compte : un pic
//     de quelques millisecondes (une requête HTTPS, par exemple) y laisse sa trace ;
//   - plus grand bloc : la mémoire libre peut être en miettes ; une réservation plus
//     grosse que ce bloc échoue, même si le total libre est supérieur.
// Une mémoire libre qui baisse d'heure en heure sans remonter trahit une fuite.
// ---------------------------------------------------------------------------
static void SuivreMemoire()
{
    static int secondes = 0;
    if (secondes++ % 10 != 0)
    {
        return;
    }

    companion::web::WebHealth sante;
    sante.freeKb = static_cast<int>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024);
    sante.lowestKb = static_cast<int>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024);
    sante.largestKb = static_cast<int>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024);
    sante.psramFreeKb = static_cast<int>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024);
    sante.uptimeSeconds = static_cast<uint32_t>(esp_timer_get_time() / 1000000);

    {
        std::lock_guard<std::mutex> verrou(verrouEtat);
        santeWeb = sante;
    }

    if (secondes % 60 == 1)   // un relevé sur six : une ligne par minute
    {
        printf("MEMOIRE|interne libre %d Ko|plus bas %d Ko|plus grand bloc %d Ko|PSRAM libre %d Ko|allumee %lu s\n",
               sante.freeKb, sante.lowestKb, sante.largestKb, sante.psramFreeKb,
               static_cast<unsigned long>(sante.uptimeSeconds));
    }
}

// ---------------------------------------------------------------------------
// Charge le modèle avec les emplacements demandés, traite tous les cas de contrôle
// avec l'agent et affiche le bilan. "afficherReponses" : n'écrire les réponses qu'une fois.
// ---------------------------------------------------------------------------
static void Mesurer(LlmEngine& moteur, WeightsLocation poids, BufferLocation tampons,
                    const char* nom, bool afficherReponses)
{
    if (!moteur.Load("model", "tokenizer", poids, tampons))
    {
        ESP_LOGE(TAG, "[%s] chargement impossible", nom);
        return;
    }

    LogMemoire();
    companion::llm::Profiler::Reset();

    // L'orchestrateur est créé APRÈS le chargement : sa grammaire lit dans le vocabulaire
    // les numéros des balises <call> et <result>.
    AgentRuntime agent(moteur, kOutils);

    int appels = 0;            // nombre total d'appels au modèle
    int tokensEcrits = 0;
    int64_t microsLecture = 0;
    int64_t microsEcriture = 0;
    int tokensLus = 0;
    int tokensReutilises = 0;   // tokens déjà présents dans le cache KV
    int outilsAppeles = 0;

    // "for (x : tableau)" ≈ foreach.
    for (const Scenario& cas : kCasControle)
    {
        ReglerOutils(cas);

        // Température 0 : toujours le token le plus probable, donc une réponse reproductible.
        const AgentAnswer reponse = agent.Run(cas.demande, /*temperature*/ 0.0f);
        const GenerationStats& stats = moteur.LastStats();

        if (afficherReponses)
        {
            // printf plutôt que ESP_LOGI : la ligne reste brute (sans couleur ni horodatage),
            // donc facile à relire par le programme de contrôle du PC.
            // Forme : AGENT|demande|tout l'échange|phrase finale (ou REFUS)
            printf("AGENT|%s|%s|%s\n", cas.demande, reponse.transcript.c_str(),
                   reponse.success ? reponse.text.c_str() : "REFUS");
            if (!reponse.success)
            {
                ESP_LOGW(TAG, "Echec : %s", reponse.problem.c_str());
            }

            // À l'écran : la phrase finale en grand, la demande en petit.
            if (kAfficherReponses)
            {
                ecran.ShowPhrase(reponse.success ? reponse.text : std::string(kPhraseDeSecours));
                ecran.ShowCaption(cas.demande);
            }
            if (kPauseAffichageMs > 0)
            {
                vTaskDelay(pdMS_TO_TICKS(kPauseAffichageMs));
            }
        }

        tokensLus += stats.promptTokens;
        tokensEcrits += stats.generatedTokens;
        microsLecture += stats.promptMicros;
        microsEcriture += stats.generationMicros;
        appels += stats.modelCalls;
        tokensReutilises += stats.reusedTokens;
        outilsAppeles += reponse.toolCalls;
    }

    const int nombre = sizeof(kCasControle) / sizeof(kCasControle[0]);   // taille d'un tableau C
    const int64_t microsTotal = microsLecture + microsEcriture;

    printf("MESURE|%s|%d demandes|%d outils appeles|%d tokens lus dont %d repris du cache|%d tokens ecrits|%d appels|%.1f appels/s|%.0f ms par reponse\n",
           nom, nombre, outilsAppeles, tokensLus, tokensReutilises, tokensEcrits, appels,
           microsTotal > 0 ? appels * 1e6 / microsTotal : 0.0,
           microsTotal / 1000.0 / nombre);

    // Répartition du temps (mesurée seulement par le moteur int8). « Autre » = le reste du total.
    using companion::llm::Profiler;
    using companion::llm::Section;
    int64_t mesure = 0;
    for (int i = 0; i < static_cast<int>(Section::Count) - 1; i++)
    {
        mesure += Profiler::micros[i];
    }

    if (mesure > 0 && microsTotal > 0)
    {
        printf("PROFIL|MatMul %.1f %%|Quantize %.1f %%|Attention %.1f %%|Autre %.1f %%\n",
               100.0 * Profiler::micros[static_cast<int>(Section::MatMul)] / microsTotal,
               100.0 * Profiler::micros[static_cast<int>(Section::Quantize)] / microsTotal,
               100.0 * Profiler::micros[static_cast<int>(Section::Attention)] / microsTotal,
               100.0 * (microsTotal - mesure) / microsTotal);
    }
}

// ---------------------------------------------------------------------------
// Banc d'essai de MatMul seul : le calcul est-il limité par le processeur ou par
// la lecture de la mémoire ? On multiplie la même quantité de poids, rangés soit
// en RAM interne (petite matrice relue en boucle), soit en PSRAM (petite matrice
// relue en boucle, puis grande matrice parcourue une fois, comme un vrai modèle).
// ---------------------------------------------------------------------------
static void BancMatMul()
{
    const int n = 352;             // longueur d'une ligne (multiple de 32)
    const int gs = 32;
    const int petit = 128;         // 128 lignes : 45 Ko, tient dans le cache du processeur
    const int grand = 4096;        // 4096 lignes : 1,4 Mo, la taille du modèle

    // Alignés sur 16 octets : condition de la version vectorielle.
    auto* x = static_cast<int8_t*>(heap_caps_aligned_alloc(16, n, MALLOC_CAP_INTERNAL));
    auto* sortie2 = static_cast<float*>(heap_caps_malloc(grand * sizeof(float), MALLOC_CAP_SPIRAM));
    auto* xs = static_cast<float*>(heap_caps_malloc(n / gs * sizeof(float), MALLOC_CAP_INTERNAL));
    auto* sortie = static_cast<float*>(heap_caps_malloc(grand * sizeof(float), MALLOC_CAP_SPIRAM));
    for (int i = 0; i < n; i++) x[i] = static_cast<int8_t>(static_cast<int>(i * 53 % 255) - 127);
    for (int i = 0; i < n / gs; i++) xs[i] = 0.01f;

    struct Cas { const char* nom; int lignes; uint32_t caps; int repetitions; };
    const Cas cas[] = {
        {"petite matrice, RAM interne", petit, MALLOC_CAP_INTERNAL, 32},
        {"petite matrice, PSRAM", petit, MALLOC_CAP_SPIRAM, 32},
        {"grande matrice, PSRAM", grand, MALLOC_CAP_SPIRAM, 1},
    };

    for (const Cas& c : cas)
    {
        const size_t taille = static_cast<size_t>(c.lignes) * n;
        auto* w = static_cast<int8_t*>(heap_caps_aligned_alloc(16, taille, c.caps));
        auto* ws = static_cast<float*>(heap_caps_malloc(taille / gs * sizeof(float), c.caps));
        if (w == nullptr || ws == nullptr) { printf("BANC|%s|allocation impossible\n", c.nom); continue; }
        // Valeurs variées, extrêmes compris (-127 et 127) : i * 37 parcourt tout l'intervalle.
        for (size_t i = 0; i < taille; i++) w[i] = static_cast<int8_t>(static_cast<int>(i * 37 % 255) - 127);
        for (size_t i = 0; i < taille / gs; i++) ws[i] = 0.01f;

        namespace ops = companion::llm::QuantizedOps;   // alias de namespace, pour raccourcir

        // Vérification : la version vectorielle doit donner EXACTEMENT les mêmes float que la référence.
        int ecarts = 0;
        if (ops::CanUsePie(x, w, n, gs))
        {
            ops::MatMulScalar(sortie, x, xs, w, ws, n, c.lignes, gs);
            ops::MatMulPie(sortie2, x, xs, w, ws, n, c.lignes, gs);
            for (int i = 0; i < c.lignes; i++)
            {
                if (sortie[i] != sortie2[i]) ecarts++;
            }
        }
        else
        {
            ecarts = -1;   // version vectorielle inutilisable (adresses non alignées)
        }

        // Chronométrage des deux versions : trois passages, on garde le meilleur.
        for (int version = 0; version < 2; version++)
        {
            if (version == 1 && ecarts != 0) break;
            int64_t meilleur = INT64_MAX;
            for (int passage = 0; passage < 3; passage++)
            {
                const int64_t debut = esp_timer_get_time();
                for (int r = 0; r < c.repetitions; r++)
                {
                    if (version == 0) ops::MatMulScalar(sortie, x, xs, w, ws, n, c.lignes, gs);
                    else ops::MatMulPie(sortie, x, xs, w, ws, n, c.lignes, gs);
                }
                const int64_t duree = esp_timer_get_time() - debut;
                if (duree < meilleur) meilleur = duree;
                vTaskDelay(1);
            }

            const double produits = static_cast<double>(taille) * c.repetitions;
            printf("BANC|%s|%s|%.2f ns par produit|%.1f millions de produits par seconde\n",
                   c.nom, version == 0 ? "reference C++" : "vectoriel PIE",
                   meilleur * 1000.0 / produits, produits / meilleur);
        }

        printf("BANC|%s|ecarts entre les deux versions : %d sur %d lignes\n", c.nom, ecarts, c.lignes);
        heap_caps_free(w);
        heap_caps_free(ws);
    }

    heap_caps_free(x);
    heap_caps_free(xs);
    heap_caps_free(sortie);
    heap_caps_free(sortie2);
}

// ---------------------------------------------------------------------------
// Mesures de fluidité (étape 8 du module 3 bis). Deux questions :
//   1. l'écran ralentit-il le modèle ? On refait les 26 réponses, écran immobile
//      puis animation en marche, et on compare les « ms par réponse » ;
//   2. le modèle ralentit-il l'écran ? On compte les images de l'animation des
//      yeux par seconde, pendant un calcul puis au repos.
// ---------------------------------------------------------------------------
static void MesurerFluidite(LlmEngine& moteur)
{
    using companion::ui::CompanionScreen;

    // 1. Écran immobile : rien ne change à l'écran pendant les 26 réponses.
    ecran.ShowCaption("Mesure : ecran immobile");
    vTaskDelay(pdMS_TO_TICKS(300));   // laisse l'écran finir de se redessiner
    Mesurer(moteur, WeightsLocation::Psram, BufferLocation::Psram, "ecran immobile", false);

    // 2. Animation en marche pendant les 26 réponses. On compte les images dessinées.
    ecran.SetBusy(true);
    vTaskDelay(pdMS_TO_TICKS(300));
    uint32_t images = CompanionScreen::AnimationFrames();
    int64_t debut = esp_timer_get_time();
    Mesurer(moteur, WeightsLocation::Psram, BufferLocation::Psram, "animation en marche", false);
    double secondes = (esp_timer_get_time() - debut) / 1e6;
    printf("FLUIDITE|animation pendant le calcul|%.1f images par seconde|%.1f s\n",
           (CompanionScreen::AnimationFrames() - images) / secondes, secondes);

    // 3. Animation seule, modèle au repos : la référence.
    images = CompanionScreen::AnimationFrames();
    debut = esp_timer_get_time();
    vTaskDelay(pdMS_TO_TICKS(5000));
    secondes = (esp_timer_get_time() - debut) / 1e6;
    printf("FLUIDITE|animation seule, modele au repos|%.1f images par seconde|%.1f s\n",
           (CompanionScreen::AnimationFrames() - images) / secondes, secondes);

    ecran.SetBusy(false);
}

// ---------------------------------------------------------------------------
// Dépose une demande dans la file. Peut être appelée par n'importe quelle tâche.
// Retour : false si la file est pleine (la demande est alors abandonnée).
// ---------------------------------------------------------------------------
static bool DeposerDemande(int tuile)
{
    // La file copie la structure : le numéro de la tuile et l'heure du dépôt.
    const Demande demande = {tuile, esp_timer_get_time()};

    // Dernier paramètre : combien de temps attendre si la file est pleine. 0 = ne pas
    // attendre. Indispensable ici : cette fonction est appelée par la tâche de LVGL, qui
    // ne doit jamais rester bloquée (l'écran se figerait).
    if (xQueueSend(fileDemandes, &demande, 0) != pdTRUE)
    {
        ESP_LOGW(TAG, "File pleine, demande abandonnee (tuile %d)", tuile);
        return false;
    }

    return true;
}

// ---------------------------------------------------------------------------
// Appelée par l'écran à chaque appui sur une tuile (voir TileHandler dans
// CompanionScreen.h). On est dans la tâche de LVGL : on dépose le numéro de la
// tuile et on rend la main tout de suite. Le reste se fait dans la tâche du LLM.
// ---------------------------------------------------------------------------
static bool SurTuile(int numero)
{
    return numero >= 0 && numero < kNombreTuiles && DeposerDemande(numero);
}

// ---------------------------------------------------------------------------
// Traduit une tuile en demande pour le modèle. S'exécute dans la tâche du LLM,
// la seule qui connaît l'état du Pomodoro.
// ---------------------------------------------------------------------------
static std::string DemandePourTuile(int tuile)
{
    // Compteurs d'appuis des tuiles à scénarios (gardés d'un appel à l'autre).
    static int appuisAir = 0;
    static int appuisMeteo = 0;

    switch (tuile)
    {
    case kTuileAir:
    {
        // Vrai outil : la demande ne porte aucune valeur, le modèle appellera read_environment.
        // Trois demandes tournent : l'état de l'air, un conseil, puis « faut-il aérer ? ».
        // Cette dernière appelle aussi la météo : sans Wi-Fi, on la saute.
        const int tour = appuisAir++ % (reseau.IsConnected() ? 3 : 2);
        return tour == 0 ? "<intent=air_etat>" : tour == 1 ? "<intent=air_conseil>" : "<intent=aerer>";
    }
    case kTuileMeteo:
    {
        // Vrai outil : la demande ne porte aucune valeur, le modèle appellera get_weather.
        // Un appui sur deux : le temps qu'il fait, puis le conseil avant de sortir.
        return appuisMeteo++ % 2 == 0 ? "<intent=meteo>" : "<intent=sortie>";
    }
    case kTuilePomodoro:
        // La même tuile lance ou interrompt, selon qu'un Pomodoro est en cours.
        return pomodoro.Running()
            ? std::string("<intent=pomodoro_stop;raison=abandon>")
            : "<intent=pomodoro_start;min=" + std::to_string(kPomodoroMinutes) + ">";
    default:
        // La demande d'accueil : l'état de l'air, lu sur le capteur.
        return "<intent=air_etat>";
    }
}

// ---------------------------------------------------------------------------
// Choisit l'expression du visage d'après l'échange. Des règles simples, écrites
// par le code : ce n'est pas le modèle qui décide de l'humeur du compagnon.
// "echange" est la ligne complète : la demande, les appels et leurs résultats.
// ---------------------------------------------------------------------------
static Face VisagePour(const std::string& echange)
{
    // find() rend npos (« introuvable ») quand le morceau cherché est absent (≈ Contains).
    const auto contient = [&echange](const char* morceau) {   // petite fonction locale (lambda)
        return echange.find(morceau) != std::string::npos;
    };

    // Air chargé ou orage : inquiet. (Ces valeurs viennent maintenant des outils.)
    if (contient("cov=haut") || contient("meteo=orage")) { return Face::Worried; }

    // La pression chute : le temps va se gâter, inquiet aussi.
    if (contient("tendance=chute")) { return Face::Worried; }

    // La fenêtre est restée ouverte et la pièce se refroidit : inquiet encore.
    if (contient("intent=fenetre")) { return Face::Worried; }

    // On se met au travail : concentré.
    if (contient("intent=pomodoro_start")) { return Face::Focused; }

    // Une bonne nouvelle : joyeux.
    if (contient("raison=fin"))
    {
        return Face::Joyful;
    }

    return Face::Serene;
}

// ---------------------------------------------------------------------------
// Fait traiter une demande par l'agent et affiche la phrase. L'agent appelle les
// outils qu'il juge nécessaires. S'exécute dans la tâche du LLM.
//   instantDepot : heure à laquelle la demande est née (pour mesurer l'attente).
// ---------------------------------------------------------------------------
// Ce que la carte montre en ce moment. Sert à écrire la légende sous la phrase,
// et à rafraîchir la météo quand c'est elle qui est affichée.
// ---------------------------------------------------------------------------
// Valeur de tuileAffichee quand la phrase ne vient d'aucune tuile (phrase écrite par le code).
static constexpr int kAucuneTuile = -10;

static int tuileAffichee = kAucuneTuile;   // la tuile dont la réponse est à l'écran
static std::string demandeAffichee;        // la demande qui a donné cette réponse (pour la rejouer)

// La météo affichée est redemandée quand elle a cet âge. (20 secondes pendant l'essai.)
static constexpr int kRafraichirMeteoSecondes = kEssaiMeteo ? 20 : 30 * 60;

// Après un rafraîchissement manqué, attendre ce temps avant de réessayer.
static constexpr int kReessayerMeteoSecondes = kEssaiMeteo ? 20 : 5 * 60;

// L'horloge, réglée par Internet une fois le Wi-Fi connecté.
static companion::wifi::ClockService horloge;

// La légende : la petite ligne sous la phrase. Pour la météo, elle dit le lieu et l'âge
// de l'information : « Météo · Paris · il y a 2 min ». « · » (point médian) = C2 B7 en UTF-8.
static std::string Legende()
{
    if (tuileAffichee < 0 || tuileAffichee >= kNombreTuiles)
    {
        return "";
    }

    std::string texte = kTuiles[tuileAffichee].label;
    if (tuileAffichee == kTuilePomodoro && pomodoro.Completed() > 0)
    {
        // « Pomodoro · 3 terminés aujourd'hui » : le compteur de la journée.
        const int termines = pomodoro.Completed();
        texte += " \xC2\xB7 " + std::to_string(termines) +
                 (termines > 1 ? " termin\xC3\xA9s aujourd'hui" : " termin\xC3\xA9 aujourd'hui");
        return texte;
    }

    const int age = meteo.AgeSeconds();
    if (tuileAffichee != kTuileMeteo || age < 0)
    {
        return texte;
    }

    if (!meteo.City().empty())
    {
        texte += " \xC2\xB7 " + meteo.City();
    }

    // La température, toujours : certaines phrases du modèle ne la disent pas (« Brouillard
    // épais, allume les feux »). « ° » (le signe degré) = C2 B0 en UTF-8.
    companion::wifi::Weather derniere;
    if (meteo.Last(derniere))
    {
        texte += " \xC2\xB7 " + std::to_string(derniere.temperature) + "\xC2\xB0";
    }

    texte += age < 60 ? std::string(" \xC2\xB7 \xC3\xA0 l'instant")
                      : " \xC2\xB7 il y a " + std::to_string(age / 60) + " min";
    return texte;
}

// À faire une fois le Wi-Fi connecté : régler l'horloge, et demander la météo une première
// fois. Cette demande apporte aussi le lieu et le décalage horaire, dont l'horloge a besoin.
// La scène animée qui accompagne une réponse de météo : le ciel d'après le mot de météo,
// le jour ou la nuit d'après le service météo, la lune d'après la date.
static companion::ui::WeatherSceneSpec ScenePour(const companion::wifi::Weather& temps)
{
    using companion::ui::Sky;
    companion::ui::WeatherSceneSpec scene;
    scene.sky = temps.kind == "soleil" ? Sky::Clear
              : temps.kind == "pluie" ? Sky::Rain
              : temps.kind == "neige" ? Sky::Snow
              : temps.kind == "orage" ? Sky::Storm
              : temps.kind == "brouillard" ? Sky::Fog
              : Sky::Clouds;
    scene.night = !temps.isDay;
    // Sans heure connue, la phase de la lune ne peut pas être calculée : pleine lune.
    scene.moonPhase = horloge.IsSet() ? companion::ui::MoonPhaseIndex(time(nullptr)) : 4;
    return scene;
}

// Ce que la ligne « Page web » des réglages et son panneau doivent montrer.
static companion::ui::CompanionScreen::WebAccess AccesWeb()
{
    companion::ui::CompanionScreen::WebAccess acces;
    if (reseau.IsConnected() && !pointAccesForce)
    {
        // Sur le Wi-Fi de la maison : le code QR est l'adresse de la page. (Si le réseau de
        // la carte a été demandé en plus, c'est lui que l'on montre : on l'a créé pour ça.)
        acces.address = reseau.IpAddress();
        acces.detail = nomReseauPret ? "ou " + NomCarte() + ".local" : "";
    }
    else if (pointAccesActif)
    {
        // Sur le réseau créé par la carte : le code QR est celui de ce réseau, au format
        // que les téléphones savent lire (« WIFI:T:WPA;S:nom;P:mot de passe;; »). Le nom
        // et le mot de passe ne contiennent ni « ; » ni « : » : rien à protéger.
        const std::string nom = NomCarte();
        acces.address = companion::wifi::WifiService::kAccessPointAddress;
        acces.title = nom;
        acces.detail = "Mot de passe : " + motDePassePointAcces;
        acces.qrText = "WIFI:T:WPA;S:" + nom + ";P:" + motDePassePointAcces + ";;";
        acces.hint = "Scanne ce code : ton t\xC3\xA9l\xC3\xA9phone rejoint le r\xC3\xA9seau de la carte et ouvre sa page. "
                     "Sinon, l'adresse est 192.168.4.1";
    }

    return acces;
}

static void DemarrerKiwibi();   // écrite plus loin, avec les messages

static void ApresConnexion()
{
    // La page web : le serveur démarre à la première connexion et reste ensuite en place,
    // même si le Wi-Fi tombe puis revient. Il tourne peut-être déjà, si la carte a d'abord
    // créé son propre réseau ; le nom en « .local », lui, s'annonce ici, une seule fois.
    static bool nomAnnonce = false;
    if ((serveurWeb.Running() || serveurWeb.Start(sourceWeb)) && !nomAnnonce)
    {
        nomAnnonce = true;
        // Le nom de la carte sur le réseau. Sans lui, il faut connaître son adresse IP,
        // que la box peut changer. Avec mDNS, la carte répond elle-même à la question
        // « qui s'appelle compagnon-xxxx.local ? » que pose un navigateur du même réseau
        // (certains téléphones Android ne la posent pas : l'adresse IP reste affichée).
        // La dernière ligne annonce qu'un serveur web est là, pour les outils qui
        // cherchent les appareils du réseau.
        const std::string nom = NomCarte();
        const bool nomme = mdns_init() == ESP_OK && mdns_hostname_set(nom.c_str()) == ESP_OK;
        if (nomme)
        {
            mdns_instance_name_set("Compagnon de bureau");
            mdns_service_add(nullptr, "_http", "_tcp", 80, nullptr, 0);
        }

        nomReseauPret = nomme;
        printf("WEB|demarre|%s|nom en .local %s\n", nom.c_str(), nomme ? "oui" : "non");
    }

    DemarrerKiwibi();

    horloge.Start();
    companion::wifi::Weather ignoree;
    meteo.Get(ignoree);
}

// ---------------------------------------------------------------------------
// « Sous le capot » : le relevé de la dernière réponse du modèle, pour la page web.
//
// Pendant chaque réponse, le moteur note les tokens qu'il écrit (ses trois favoris, leur
// probabilité, le temps de calcul). À la fin, ce relevé est mis en forme avec le reste de
// l'échange (la demande, les résultats des outils) et gardé pour la page « /capot ».
// Noter ne change rien à la réponse : le moteur calcule ses probabilités sur une copie.
// ---------------------------------------------------------------------------
static constexpr float kTemperature = 0.8f;   // les réglages du tirage, pour toutes les réponses
static constexpr float kTopP = 0.9f;

static LlmEngine* moteurReleve = nullptr;                       // le moteur des tuiles, une fois chargé
static std::vector<companion::llm::TokenTrace> releveTokens;    // rempli par le moteur (tâche du LLM seulement)
static companion::web::WebTrace releveWeb;                      // le dernier relevé mis en forme (sous verrouEtat)
static std::atomic<uint32_t> numeroReleve{0};
static bool demandeDeLaPage = false;                            // true pendant une demande posée par la page

// Les demandes que la page peut poser : le nom de l'intention, et la tuile dont la réponse
// prend la légende (la scène animée pour la météo). Mêmes noms que les boutons de capot.html.
struct IntentionCapot
{
    const char* nom;
    int tuile;
};
static constexpr IntentionCapot kIntentionsCapot[] = {
    {"air_etat", kTuileAir},   {"air_conseil", kTuileAir},  {"aerer", kTuileAir},
    {"meteo", kTuileMeteo},    {"sortie", kTuileMeteo},     {"prevision", kAucuneTuile},
    {"parapluie", kAucuneTuile}, {"barometre", kAucuneTuile},
};
static std::atomic<int> intentionCapot{0};   // la demande choisie par la page, pour la tâche du LLM

// Le texte d'un token tel qu'on peut l'écrire dans la page. Un token est une suite
// d'octets : il peut être la MOITIÉ d'une lettre accentuée (deux octets en UTF-8), ou un
// caractère de commande. Ces cas-là sont écrits sous forme de code, « 0xC3 ».
static std::string TexteToken(const std::string& brut)
{
    bool lisible = !brut.empty();
    for (size_t i = 0; i < brut.size() && lisible;)
    {
        const auto octet = static_cast<unsigned char>(brut[i]);
        // Le premier octet d'un caractère dit combien d'octets le composent.
        const size_t longueur = octet < 0x80 ? 1 : (octet & 0xE0) == 0xC0 ? 2 : (octet & 0xF0) == 0xE0 ? 3 :
                                (octet & 0xF8) == 0xF0 ? 4 : 0;
        lisible = longueur != 0 && i + longueur <= brut.size() && octet >= 0x20;
        for (size_t suite = 1; suite < longueur && lisible; suite++)
        {
            lisible = (static_cast<unsigned char>(brut[i + suite]) & 0xC0) == 0x80;
        }
        i += longueur;
    }
    if (lisible)
    {
        return brut;
    }

    std::string codes;
    for (const char c : brut)
    {
        char code[8];
        snprintf(code, sizeof(code), "%s0x%02X", codes.empty() ? "" : " ", static_cast<unsigned>(static_cast<unsigned char>(c)));
        codes += code;
    }
    return codes;
}

// Met en forme le relevé d'un échange terminé et le range pour la page.
static void PublierReleve(const std::string& demande, const AgentAnswer& reponse, float millisecondes)
{
    const companion::llm::BpeTokenizer& vocabulaire = moteurReleve->Tokenizer();
    const companion::llm::GenerationStats& mesures = moteurReleve->LastStats();

    companion::web::WebTrace releve;
    releve.origin = demandeDeLaPage ? "page" : "carte";
    releve.request = demande;
    releve.phrase = reponse.phrase;
    releve.text = reponse.text;
    releve.problem = reponse.problem;
    releve.success = reponse.success;
    releve.readTokens = mesures.promptTokens;
    releve.reusedTokens = mesures.reusedTokens;
    releve.writtenTokens = mesures.generatedTokens;
    releve.modelCalls = mesures.modelCalls;
    releve.vocabulary = vocabulaire.VocabSize();
    releve.millis = millisecondes;
    releve.temperature = kTemperature;
    releve.topP = kTopP;

    // L'échange, dans l'ordre : la demande (écrite par le code), puis à chaque tour ce que
    // le modèle a écrit, suivi du résultat de l'outil qu'il a appelé (écrit par le code).
    releve.steps.push_back({false, demande, {}});
    const int tours = releveTokens.empty() ? 0 : releveTokens.back().step + 1;
    for (int tour = 0; tour < tours; tour++)
    {
        companion::web::WebTraceStep& etape = releve.steps.emplace_back();
        etape.model = true;
        for (const companion::llm::TokenTrace& note : releveTokens)
        {
            if (note.step != tour)
            {
                continue;
            }

            companion::web::WebTraceToken& token = etape.tokens.emplace_back();
            token.end = note.token == companion::llm::BpeTokenizer::kBosToken;
            token.text = token.end ? "" : TexteToken(vocabulaire.TokenText(note.token));
            token.percent = note.probability * 100.0f;
            token.millis = note.micros / 1000.0f;
            token.allowed = note.allowed;
            for (int i = 0; i < 3; i++)
            {
                const int favori = note.best[i].token;
                token.best[i].text = favori < 0 ? "" : favori == companion::llm::BpeTokenizer::kBosToken
                                         ? "(fin)" : TexteToken(vocabulaire.TokenText(favori));
                token.best[i].percent = note.best[i].probability * 100.0f;
            }
        }

        if (tour < static_cast<int>(reponse.calls.size()))
        {
            releve.steps.push_back({false, reponse.calls[static_cast<size_t>(tour)].result + ">", {}});
        }
    }

    {
        std::lock_guard<std::mutex> verrou(verrouEtat);
        releve.number = numeroReleve.load() + 1;
        releveWeb = std::move(releve);
    }
    numeroReleve++;
}

// Une demande de la page à laquelle le CODE a répondu seul, sans appeler le modèle (pas de
// Wi-Fi pour les prévisions, baromètre sans tendance). La page reçoit un relevé sans token,
// qui porte la phrase du code : elle n'attend pas une réponse qui ne viendra pas.
static void PublierEmpechement(const std::string& demande, const char* phrase)
{
    companion::web::WebTrace releve;
    releve.origin = "page";
    releve.request = demande;
    releve.problem = phrase;
    releve.vocabulary = moteurReleve != nullptr ? moteurReleve->Tokenizer().VocabSize() : 0;
    releve.temperature = kTemperature;
    releve.topP = kTopP;
    releve.steps.push_back({false, demande, {}});

    {
        std::lock_guard<std::mutex> verrou(verrouEtat);
        releve.number = numeroReleve.load() + 1;
        releveWeb = std::move(releve);
    }
    numeroReleve++;
}

// Pose une demande au modèle, en relevant son travail pour la page « sous le capot ».
static AgentAnswer LancerAgent(AgentRuntime& agent, const std::string& demande, uint64_t graine)
{
    if (moteurReleve == nullptr)
    {
        return agent.Run(demande, kTemperature, kTopP, graine);
    }

    releveTokens.clear();
    moteurReleve->SetTrace(&releveTokens);
    const int64_t debut = esp_timer_get_time();
    AgentAnswer reponse = agent.Run(demande, kTemperature, kTopP, graine);
    const float millisecondes = (esp_timer_get_time() - debut) / 1000.0f;
    moteurReleve->SetTrace(nullptr);
    PublierReleve(demande, reponse, millisecondes);
    return reponse;
}

uint32_t SourceWeb::TraceNumber()
{
    return numeroReleve.load();
}

void SourceWeb::Trace(companion::web::WebTrace& trace)
{
    std::lock_guard<std::mutex> verrou(verrouEtat);
    trace = releveWeb;
}

// Tâche du SERVEUR WEB : la page pose une demande. On retient laquelle, puis on dépose une
// demande dans la file, comme le ferait une tuile : c'est la tâche du LLM qui la traitera.
bool SourceWeb::Ask(const std::string& intent)
{
    for (size_t i = 0; i < std::size(kIntentionsCapot); i++)
    {
        if (intent == kIntentionsCapot[i].nom)
        {
            intentionCapot.store(static_cast<int>(i));
            return DeposerDemande(kDemandeCapot);
        }
    }

    return false;   // intention inconnue
}

// Tâche du SERVEUR WEB : la page demande un redémarrage, un arrêt, ou le réseau de la
// carte. On note seulement la demande : la tâche principale l'exécutera dans la seconde,
// ce qui laisse à la réponse le temps de partir vers la page.
void SourceWeb::Board(companion::web::WebBoardAction action)
{
    using companion::web::WebBoardAction;
    switch (action)
    {
    case WebBoardAction::Restart: alimentationDemandee.store(1); break;
    case WebBoardAction::Shutdown: alimentationDemandee.store(2); break;
    case WebBoardAction::AccessPointOn: pointAccesDemande.store(1); break;
    case WebBoardAction::AccessPointOff: pointAccesDemande.store(0); break;
    }
}

// ---------------------------------------------------------------------------
//   discret : true pour une demande que personne n'a faite (rafraîchissement de la météo).
//             L'écran ne passe pas en « réflexion », et en cas d'échec rien ne change.
// La phrase au fil de l'eau : pendant que le modèle écrit sa phrase, l'agent en donne le
// brouillon après chaque token, et cet objet le pose à l'écran. On voit ainsi la phrase
// s'écrire, lettre après lettre, au lieu de la voir arriver d'un bloc.
// À false : la phrase n'apparaît qu'une fois terminée (pour comparer les vitesses).
static constexpr bool kPhraseAuFilDeLEau = true;

class BrouillonEcran : public companion::agents::IPhraseListener
{
public:
    // Le modèle écrit un token toutes les 15 millisecondes environ, bien plus vite que
    // l'écran ne se redessine (une trentaine d'images par seconde). Poser chaque brouillon
    // ferait attendre le modèle pour des images que personne ne verrait : on n'en pose
    // qu'un toutes les 50 millisecondes. La phrase complète, elle, est posée à la fin par
    // TraiterDemande, quoi qu'il arrive.
    static constexpr int64_t kEcartUs = 50 * 1000;

    void OnPhraseDraft(const std::string& text) override
    {
        const int64_t maintenant = esp_timer_get_time();
        if (maintenant - dernierUs < kEcartUs)
        {
            return;
        }

        dernierUs = maintenant;
        ecran.ShowPhraseDraft(text);
        count++;
    }

    int count = 0;           // nombre de brouillons posés à l'écran pour la demande en cours
    int64_t dernierUs = 0;   // instant du dernier brouillon posé
};
static BrouillonEcran brouillonEcran;

static void TraiterDemande(LlmEngine& moteur, AgentRuntime& agent, const std::string& demande, int64_t instantDepot,
                           bool discret = false)
{
    const int64_t debut = esp_timer_get_time();
    if (!discret)
    {
        ecran.SetBusy(true);   // déjà fait si la demande vient d'une tuile ; sans effet alors
    }

    // Température 0,8 et top-p 0,9 : le modèle choisit parmi les suites probables au lieu
    // de toujours prendre la première. La même demande donne ainsi des phrases variées.
    // Les appels d'outils, eux, restent exacts : la grammaire les encadre.
    // La graine du hasard vient de l'horloge ; « | 1 » la rend impaire, donc jamais nulle.
    const uint64_t graine = static_cast<uint64_t>(debut) | 1;
    const int echecsMeteoAvant = meteo.Failures();
    const int echecsCapteurAvant = ambiance.Failures();
    // Une demande discrète ne montre rien avant d'avoir réussi : pas de brouillon pour elle.
    brouillonEcran.count = 0;
    agent.SetPhraseListener(kPhraseAuFilDeLEau && !discret ? &brouillonEcran : nullptr);
    const AgentAnswer reponse = LancerAgent(agent, demande, graine);
    agent.SetPhraseListener(nullptr);

    // En cas d'échec (appel impossible, phrase refusée, réponse coupée) : phrase de secours.
    // Cas particulier : la météo a manqué pendant cette demande. On le dit clairement,
    // avec la raison la plus probable.
    std::string finale = reponse.success ? reponse.text : std::string(kPhraseDeSecours);
    if (!reponse.success && meteo.Failures() != echecsMeteoAvant)
    {
        finale = reseau.IsConnected() ? "Je n'arrive pas \xC3\xA0 obtenir la m\xC3\xA9t\xC3\xA9o."
                                      : "Sans Wi-Fi, je ne connais pas la m\xC3\xA9t\xC3\xA9o. Appuie sur Wi-Fi pour me connecter.";
    }
    if (!reponse.success && ambiance.Failures() != echecsCapteurAvant)
    {
        // Le capteur n'a rien rendu : absent, débranché, ou muet depuis une minute.
        finale = "Je n'arrive pas \xC3\xA0 lire mon capteur.";
    }
    if (!reponse.success)
    {
        ESP_LOGW(TAG, "Echec : %s", reponse.problem.c_str());
    }

    if (discret && !reponse.success)
    {
        // Rafraîchissement manqué : on garde la phrase déjà à l'écran.
        return;
    }

    // Une réponse de météo : la scène animée prend la place du visage.
    companion::wifi::Weather temps;
    const bool avecScene = reponse.success && tuileAffichee == kTuileMeteo && meteo.Last(temps);
    ecran.ShowPhrase(finale, /*keepScene*/ avecScene);
    if (avecScene)
    {
        ecran.ShowWeatherScene(ScenePour(temps));   // dessinée quand l'écran quitte la « réflexion »
    }

    if (!discret)
    {
        ecran.SetFace(VisagePour(reponse.transcript));   // retenue ; dessinée à la ligne suivante
        ecran.SetBusy(false);   // les tuiles redeviennent actives, le visage quitte la « réflexion »
    }

    ecran.ShowCaption(Legende());
    ecran.SetSelectedTile(tuileAffichee);   // l'icône de cette tuile change de couleur

    // Trois durées, en millisecondes :
    //   attente : entre la naissance de la demande et le début du traitement ;
    //   calcul  : le traitement lui-même (outils, génération, marqueurs, affichage demandé) ;
    //   total   : ce que ressent l'utilisateur, du doigt à la phrase.
    const int64_t fin = esp_timer_get_time();
    printf("TUILE|%s|%s|%d outil(s), %d appels au modele|attente %.0f ms|calcul %.0f ms|total %.0f ms\n",
           reponse.transcript.c_str(), finale.c_str(), reponse.toolCalls, moteur.LastStats().modelCalls,
           (debut - instantDepot) / 1000.0, (fin - debut) / 1000.0, (fin - instantDepot) / 1000.0);
    if (brouillonEcran.count > 0)
    {
        printf("BROUILLON|%d morceaux affiches pendant l'ecriture\n", brouillonEcran.count);
    }
}

// ---------------------------------------------------------------------------
// Écrit « 2 min 05 s » à la suite d'un texte.
// ---------------------------------------------------------------------------
// Met à jour une tuile « en cours ».
//   reste : secondes restantes, ou -1 si rien ne tourne (la tuile reprend son aspect normal) ;
//   total : durée complète, en secondes.
static void AfficherProgression(int tuile, int reste, int total)
{
    if (reste < 0)
    {
        ecran.ClearTileProgress(tuile);
        return;
    }

    // snprintf : comme printf, mais dans un tableau de caractères, sans jamais le déborder.
    char texte[16];
    snprintf(texte, sizeof(texte), "%d:%02d", reste / 60, reste % 60);
    const int ecoule = total > 0 ? (total - reste) * 100 / total : 0;
    ecran.SetTileProgress(tuile, texte, ecoule);
}

// ---------------------------------------------------------------------------
// Fait vivre le capteur d'ambiance et écrit ses mesures dans les logs : une par minute
// en temps normal, toutes pendant l'essai (kEssaiCapteur). Ces lignes servent à régler
// les seuils de qualité de l'air :
//   CAPTEUR|température|humidité|résistance de gaz|référence d'air propre|niveau
// ---------------------------------------------------------------------------
static companion::sensors::Environment derniereMesure;   // la dernière mesure prise
static bool nouvelleMesure = false;                       // true : elle n'a pas encore été examinée

// ---------------------------------------------------------------------------
// Au démarrage : ouvre le journal des mesures et recopie les plus récentes dans
// l'historique, pour que les courbes reprennent là où elles en étaient. À appeler avant
// la première mesure.
// ---------------------------------------------------------------------------
static void ChargerHistorique()
{
    if (!kHistoriqueEnFlash)
    {
        return;
    }

    journalOuvert = journalMesures.Open();
    if (!journalOuvert)
    {
        // La carte continue sans journal : les courbes repartiront de zéro, comme avant.
        printf("HISTORIQUE|journal indisponible\n");
        return;
    }

    // "static" : le tableau (3,5 Ko) vit hors de la pile de la tâche.
    static companion::sensors::HistorySample relues[companion::sensors::EnvironmentHistory::kCapacity];
    const int nombre = journalMesures.ReadLast(relues);
    for (int i = 0; i < nombre; i++)
    {
        historique.Add(relues[i]);
    }
    printf("HISTORIQUE|%d mesure(s) relue(s)\n", nombre);
}

static void EnvoyerMesures(const companion::sensors::Environment& mesure);   // écrite plus loin

static void SuivreCapteur()
{
    if (!ambiance.Tick())
    {
        return;   // pas de nouvelle mesure à ce passage
    }

    companion::sensors::Environment mesure;
    if (!ambiance.Get(mesure))
    {
        return;
    }

    // La mesure est gardée pour l'alerte d'aération, examinée par Surveiller().
    derniereMesure = mesure;
    nouvelleMesure = true;
    mesureConnue = true;
    EnvoyerMesures(mesure);

    // L'historique des courbes : une mesure toutes les 5 minutes (toutes les 10 secondes
    // pendant l'essai, pour voir une courbe sans attendre). La première attend une minute
    // après le démarrage : avant, le capteur de gaz n'est pas encore chaud et la carte n'a
    // pas encore reçu l'heure par le Wi-Fi, la mesure serait donc incomplète.
    // (dernierReleve part de 0, l'instant du démarrage : la même comparaison sert aux deux cas.)
    static int64_t dernierReleve = 0;
    const int64_t maintenant = esp_timer_get_time();
    const int attente = dernierReleve == 0 ? std::min(60, kHistoriquePeriodeSecondes) : kHistoriquePeriodeSecondes;
    if ((maintenant - dernierReleve) / 1000000 >= attente)
    {
        dernierReleve = maintenant;
        companion::sensors::HistorySample releve;
        releve.temperatureTenths = static_cast<int16_t>(mesure.temperatureTenths);
        releve.humidity = static_cast<int16_t>(mesure.humidity);
        // En centaines d'ohms, bornées à ce que tient un entier de 16 bits (3,2 mégohms).
        releve.gasHundredOhms = static_cast<int16_t>(std::min(mesure.gasOhms / 100.0f, 32767.0f));
        // Pendant les premières minutes après la mise sous tension, le capteur de gaz se
        // stabilise et rend des valeurs trop basses : on note « mesure absente » (un trou
        // dans la courbe) plutôt qu'un faux creux à chaque redémarrage.
        if (ambiance.IsWarmingUp())
        {
            releve.gasHundredOhms = 0;
        }
        // La pression, en dixièmes d'hectopascal. Hors de ce qu'on rencontre sur Terre
        // (300 hPa au sommet de l'Everest, 1 085 au record), la mesure est notée absente.
        if (mesure.pressureHpa >= 300.0f && mesure.pressureHpa <= 1100.0f)
        {
            releve.pressureTenths = static_cast<uint16_t>(lroundf(mesure.pressureHpa * 10.0f));
        }
        // La date, si la carte la connaît (elle ne l'a qu'une fois connectée au Wi-Fi).
        releve.epochSeconds = horloge.IsSet() ? static_cast<uint32_t>(time(nullptr)) : 0;
        {
            std::lock_guard<std::mutex> verrou(verrouEtat);   // la page web lit le même historique
            historique.Add(releve);
        }

        // La même mesure dans le journal en flash, pour la retrouver après un redémarrage.
        std::lock_guard<std::mutex> verrou(verrouJournal);    // idem pour le journal
        if (journalOuvert && !journalMesures.Append(releve))
        {
            ESP_LOGW(TAG, "Mesure non ecrite dans le journal");
        }
    }

    // Les logs : une ligne par minute en temps normal, toutes pendant l'essai.
    static int mesures = 0;
    const int periode = kEssaiCapteur ? 1 : 60 / companion::sensors::EnvironmentService::kPeriodSeconds;
    if (mesures++ % periode != 0)
    {
        return;
    }

    printf("CAPTEUR|%d degres|%d %%|gaz %.0f ohms|reference %.0f ohms|cov=%s%s\n",
           mesure.temperature, mesure.humidity, mesure.gasOhms, ambiance.Baseline(),
           companion::sensors::ToCorpusWord(mesure.air),
           ambiance.IsWarmingUp() ? " (stabilisation)" : "");

    // Le baromètre, sur sa propre ligne : la pression de cette mesure, la moyenne en cours,
    // puis la variation ramenée à trois heures et la tendance, une fois connues.
    //   BAROMETRE|pression|moyenne|minutes observées|variation|tendance
    const companion::sensors::PressureTrend& barometre = ambiance.Barometer();
    float variation = 0.0f;
    if (barometre.ChangePerThreeHours(variation))
    {
        printf("BAROMETRE|%.2f hPa|moyenne %.2f hPa|%d min|%+.2f hPa en 3 h|%s\n",
               mesure.pressureHpa, barometre.CurrentHpa(), barometre.SpanMinutes(), variation,
               companion::sensors::ToCorpusWord(barometre.Tendency()));
    }
    else
    {
        printf("BAROMETRE|%.2f hPa|moyenne %.2f hPa|%d min|tendance pas encore connue\n",
               mesure.pressureHpa, barometre.CurrentHpa(), barometre.SpanMinutes());
    }
}

// ---------------------------------------------------------------------------
// Fonction de l'horloge de veille et du panneau des courbes : on a touché l'écran.
// Tâche LVGL : déposer une demande, rien d'autre. (Le panneau s'est déjà refermé.)
// ---------------------------------------------------------------------------
static bool SurReveil(int /*numero*/)
{
    return DeposerDemande(kDemandeReveil);
}

// ---------------------------------------------------------------------------
// Fonction du visage : on l'a touché. L'écran a déjà réagi tout seul (sourire, rire,
// bouderie, sursaut) ; il reste le son, et à compter ce geste comme un signe de vie pour
// que l'horloge de veille ne vienne pas l'interrompre.
// Tâche LVGL : jouer un son (une simple mise en file) et déposer une demande, rien d'autre.
// ---------------------------------------------------------------------------
static void SurVisage(companion::ui::FaceTouch geste)
{
    using companion::ui::FaceTouch;
    if (geste == FaceTouch::Laugh && !sons.Busy())
    {
        sons.Play(companion::audio::Sound::Giggle);
    }
    else if (geste == FaceTouch::Sulk)
    {
        sons.Play(companion::audio::Sound::Grumble);
    }
    DeposerDemande(kDemandeReveil);
}

// true entre le moment où le visage s'assoupit et la demande suivante. Tâche principale.
static bool visageAssoupi = false;

// Le visage s'assoupit quelques secondes avant l'arrivée de l'horloge de veille.
static constexpr int kSecondesAssoupissement = 8;

// ---------------------------------------------------------------------------
// La veille : quand personne ne demande rien, une horloge recouvre l'écran.
// ---------------------------------------------------------------------------
static bool enVeille = false;        // true : la carte est en veille (horloge affichée si l'heure est connue)
static int secondesSansDemande = 0;  // temps écoulé depuis la dernière demande : la veille arrive à 60

// L'économie d'écran. Le rétroéclairage est ce que l'écran consomme de plus : quand personne
// ne s'en sert, on le baisse en trois temps (si la « veille automatique » est activée dans
// les réglages) :
//   1. l'horloge de veille apparaît, à la luminosité normale ;
//   2. une minute plus tard, l'écran s'ATTÉNUE : l'heure reste lisible dans la pénombre ;
//   3. après le délai choisi dans les réglages, l'écran s'ÉTEINT.
// Un toucher rallume tout et ramène à l'écran normal. Seul l'écran dort : le capteur, les
// alertes, le Pomodoro et le journal des mesures continuent comme si de rien n'était.
enum class NiveauEcran { Normal, Attenue, Eteint };
static NiveauEcran niveauEcran = NiveauEcran::Normal;

// Délai entre l'apparition de l'horloge et l'atténuation, en secondes.
static constexpr int kAttenuationApresHorloge = 60;

// Délai avant l'atténuation quand l'horloge de veille est réglée sur « jamais ».
static constexpr int kAttenuationSansHorloge = 120;

// L'alerte d'aération. Pendant l'essai du capteur, la retenue est raccourcie pour voir une
// alerte sans attendre : situation confirmée en 3 mesures, pas de silence au démarrage.
static companion::sensors::AirAlertPolicy alertes(
    kEssaiCapteur ? companion::sensors::AirAlertPolicy::Settings{3, 60, 120, 0}
                  : companion::sensors::AirAlertPolicy::Settings{});

// La politique d'alerte du baromètre : prévient une fois quand la pression a vraiment
// beaucoup baissé (voir PressureTrend.h).
static companion::sensors::PressureAlertPolicy alerteBarometre;

// Le guetteur de fenêtre ouverte : il reconnaît l'ouverture à la chute de la température
// et demande un rappel si la fenêtre reste ouverte (voir WindowWatch.h).
static companion::sensors::WindowWatch fenetre;
static bool rappelFenetreEnAttente = false;   // un rappel est dû, à afficher dès que possible
static std::string texteVeille;      // ce que l'horloge montre en ce moment (pour ne redessiner qu'au changement)
static std::string citationVeille;   // la citation tirée au sort à l'entrée en veille ; vide : aucune

// L'aspect de l'horloge (numérique ou analogique) se change par un double appui, dans la
// tâche de LVGL. Pour qu'il survive à un redémarrage, on le garde en mémoire permanente
// (NVS, espace "companion", clé "clock_mode" : 0 = numérique, 1 = analogique).
static bool aspectRetenu = false;   // la valeur actuellement en mémoire permanente

// Au démarrage : relit l'aspect choisi la dernière fois et le donne à l'écran.
static void ChargerAspectHorloge()
{
    nvs_handle_t memoire;
    if (nvs_open("companion", NVS_READONLY, &memoire) == ESP_OK)
    {
        uint8_t valeur = 0;
        if (nvs_get_u8(memoire, "clock_mode", &valeur) == ESP_OK)
        {
            aspectRetenu = valeur != 0;
        }

        nvs_close(memoire);
    }

    // Pendant l'essai du capteur, on force l'horloge analogique pour la vérifier dans les
    // logs sans toucher l'écran (et on n'écrit rien en mémoire permanente).
    ecran.SetIdleClockAnalog(kEssaiCapteur ? true : aspectRetenu);
}

// Pendant la veille, une fois par seconde : si le double appui a changé l'aspect, on l'écrit.
static void RetenirAspectHorloge()
{
    const bool aspect = ecran.IdleClockAnalog();
    if (kEssaiCapteur || aspect == aspectRetenu)
    {
        return;
    }

    aspectRetenu = aspect;
    nvs_handle_t memoire;
    if (nvs_open("companion", NVS_READWRITE, &memoire) == ESP_OK)
    {
        nvs_set_u8(memoire, "clock_mode", aspect ? 1 : 0);
        nvs_commit(memoire);   // nvs_set prépare l'écriture, nvs_commit la rend définitive
        nvs_close(memoire);
    }

    printf("HORLOGE|%s\n", aspect ? "analogique" : "numerique");
}

// Sort de la veille : l'horloge disparaît, les tuiles sont de nouveau accessibles.
static void QuitterVeille()
{
    enVeille = false;
    texteVeille.clear();
    ecran.HideIdleClock();

    // L'écran retrouve sa luminosité s'il était atténué ou éteint.
    if (niveauEcran != NiveauEcran::Normal)
    {
        niveauEcran = NiveauEcran::Normal;
        ecran.LeaveStandby();
        printf("SOMMEIL|ecran rallume\n");
    }
}

// Affiche ou met à jour l'horloge de veille. Appelée chaque seconde pendant la veille ;
// l'écran n'est touché que lorsque le texte change (une fois par minute).
static void AfficherVeille()
{
    // Sans Wi-Fi, la carte ne connaît pas l'heure : pas d'horloge, seul le visage s'endort.
    if (!meteo.UtcOffsetKnown() || !horloge.IsSet())
    {
        return;
    }

    const std::string heure = horloge.FormatTime(meteo.UtcOffsetSeconds());
    const std::string date = horloge.FormatDate(meteo.UtcOffsetSeconds());

    // L'ambiance de la pièce, si le capteur a une mesure récente : « 24° » et « 28 % »
    // (l'espace devant le signe % est insécable, U+00A0).
    // (On vérifie l'âge AVANT d'appeler Get, qui compterait sinon un échec du capteur.)
    std::string temperature;
    std::string humidite;
    const int age = ambiance.AgeSeconds();
    companion::sensors::Environment mesure;
    if (age >= 0 && age <= companion::sensors::EnvironmentService::kMaxAgeSeconds && ambiance.Get(mesure))
    {
        temperature = std::to_string(mesure.temperature) + "\xC2\xB0";
        humidite = std::to_string(mesure.humidity) + "\xC2\xA0%";
    }

    // La citation a été tirée au sort à l'entrée en veille : elle ne change pas tant que
    // l'horloge reste à l'écran (vide : pas de citation, ou réglage coupé).
    const std::string& citation = citationVeille;

    const std::string texte = heure + "|" + date + "|" + temperature + "|" + humidite + "|" + citation;
    if (texte == texteVeille)
    {
        return;
    }

    texteVeille = texte;
    ecran.ShowIdleClock(heure, date, temperature, humidite, citation, horloge.SecondsOfDay(meteo.UtcOffsetSeconds()),
                        SurReveil, kDemandeReveil);
    printf("VEILLE|%s|%s|%s|%s|%s|%s\n", heure.c_str(), date.c_str(), temperature.c_str(), humidite.c_str(),
           ecran.IdleClockAnalog() ? "analogique" : "numerique", citation.c_str());
}

// ---------------------------------------------------------------------------
// Les réglages : volume du son, luminosité de l'écran, délai de l'horloge de veille,
// veille automatique de l'écran et délai avant son extinction.
// L'écran montre le panneau et retient ce que le doigt choisit ; ici, on applique ces
// choix et on les garde en mémoire permanente (NVS, espace "companion") :
//   set_vol (0 à 100), set_bri (10 à 100), set_idle (secondes ; 0 = jamais),
//   set_auto (1 = veille automatique de l'écran), set_off (secondes ; 0 = jamais éteint),
//   set_move (1 = le détecteur de mouvement rallume l'écran),
//   set_flip (1 = l'écran est retourné de 180 degrés).
// ---------------------------------------------------------------------------
static companion::ui::CompanionScreen::Settings reglages;   // les réglages en vigueur

// L'humeur du visage : il transpire quand la pièce est chaude, frissonne quand elle est
// froide, bâille le soir, porte un bonnet en décembre… Ce réglage se change par la page web
// seulement ; il est gardé à part des réglages du panneau de l'écran (clé « set_mood »).
static bool humeurVisage = true;
static companion::ui::Mood humeurMontree = companion::ui::Mood::None;
static companion::ui::FaceDecor decorMontre = companion::ui::FaceDecor::None;

// La plage de nuit : entre ces deux heures (en minutes depuis minuit), la carte se tait.
//   - pas d'alerte spontanée (air, baromètre, fenêtre ouverte), pas de bonjour ;
//   - pas de son à l'arrivée d'un message (il s'affiche quand même) ;
//   - l'écran s'éteint après une minute sans signe de vie. Le détecteur de mouvement, lui,
//     marche comme le jour : s'approcher rallume l'écran.
// Le réveil, lui, sonne toujours, et tout ce que l'on demande en touchant l'écran marche
// comme le jour. Réglages de la page web (clés « night_on », « night_from », « night_to »).
static bool nuitActive = true;
static int nuitDebut = 23 * 60;
static int nuitFin = 7 * 60;
static constexpr int kExtinctionNuitSecondes = 60;

static bool HeureLocale(int64_t& secondes);   // écrite plus bas, avec le réveil

// Fait-il nuit, au sens de ce réglage ? Jamais tant que la carte ne connaît pas l'heure.
static bool EstLaNuit()
{
    int64_t locale = 0;
    if (!nuitActive || !HeureLocale(locale))
    {
        return false;
    }

    const int minute = static_cast<int>(locale % 86400) / 60;
    return companion::tools::InNightRange(minute, nuitDebut, nuitFin);
}
static bool reglagesOuverts = false;                        // true : le panneau est à l'écran

// Le délai avant l'horloge de veille, en secondes ; 0 = jamais. (30 s pendant l'essai du capteur.)
static int SommeilApresSecondes()
{
    return kEssaiCapteur ? 30 : reglages.idleSeconds;
}

// Applique les réglages au haut-parleur et à l'écran.
static void AppliquerReglages()
{
    sons.SetVolume(reglages.volume);
    ecran.SetBrightness(reglages.brightness);

    // Le sens de l'écran. Une ligne de log à chaque changement réel (et une au démarrage
    // si l'écran est retourné).
    static bool retourne = false;
    ecran.SetFlipped(reglages.flipped);
    if (reglages.flipped != retourne)
    {
        retourne = reglages.flipped;
        printf("ECRAN|sens|%s\n", retourne ? "retourne" : "normal");
    }
}

// Au démarrage : relit les réglages gardés. Une clé jamais écrite laisse la valeur par défaut.
static void ChargerReglages()
{
    nvs_handle_t memoire;
    if (nvs_open("companion", NVS_READONLY, &memoire) == ESP_OK)
    {
        int32_t valeur = 0;
        if (nvs_get_i32(memoire, "set_vol", &valeur) == ESP_OK)
        {
            reglages.volume = std::clamp<int>(valeur, 0, 100);
        }
        if (nvs_get_i32(memoire, "set_bri", &valeur) == ESP_OK)
        {
            reglages.brightness = std::clamp<int>(valeur, 10, 100);
        }
        if (nvs_get_i32(memoire, "set_idle", &valeur) == ESP_OK)
        {
            reglages.idleSeconds = std::max<int>(valeur, 0);
        }
        if (nvs_get_i32(memoire, "set_auto", &valeur) == ESP_OK)
        {
            reglages.autoStandby = valeur != 0;
        }
        if (nvs_get_i32(memoire, "set_off", &valeur) == ESP_OK)
        {
            reglages.offSeconds = std::max<int>(valeur, 0);
        }
        if (nvs_get_i32(memoire, "set_move", &valeur) == ESP_OK)
        {
            reglages.wakeOnMotion = valeur != 0;
        }
        if (nvs_get_i32(memoire, "set_flip", &valeur) == ESP_OK)
        {
            reglages.flipped = valeur != 0;
        }
        if (nvs_get_i32(memoire, "set_quote", &valeur) == ESP_OK)
        {
            reglages.quotes = valeur != 0;
        }
        if (nvs_get_i32(memoire, "set_greet", &valeur) == ESP_OK)
        {
            reglages.greetings = valeur != 0;
        }
        if (nvs_get_i32(memoire, "set_mood", &valeur) == ESP_OK)
        {
            humeurVisage = valeur != 0;
        }
        if (nvs_get_i32(memoire, "night_on", &valeur) == ESP_OK)
        {
            nuitActive = valeur != 0;
        }
        if (nvs_get_i32(memoire, "night_from", &valeur) == ESP_OK)
        {
            nuitDebut = std::clamp<int>(valeur, 0, companion::tools::kMinutesPerDay - 1);
        }
        if (nvs_get_i32(memoire, "night_to", &valeur) == ESP_OK)
        {
            nuitFin = std::clamp<int>(valeur, 0, companion::tools::kMinutesPerDay - 1);
        }

        nvs_close(memoire);
    }

    AppliquerReglages();
    printf("REGLAGES|charges|volume %d|luminosite %d|veille %d s|veille auto %d|extinction %d s|mouvement %d|"
           "citations %d|accueil %d\n",
           reglages.volume, reglages.brightness, reglages.idleSeconds, reglages.autoStandby ? 1 : 0,
           reglages.offSeconds, reglages.wakeOnMotion ? 1 : 0, reglages.quotes ? 1 : 0, reglages.greetings ? 1 : 0);
}

// Tâche LVGL : le doigt vient de lâcher le curseur du volume. On applique le volume et on
// joue une note pour le faire entendre. Deux appels sans attente (une variable, une file) :
// rien ici ne bloque la tâche de l'écran.
static void SurVolume(int volume)
{
    sons.SetVolume(volume);
    sons.Play(companion::audio::Sound::Feedback);
}

// Tâche LVGL : on a touché « Fermer ». Comme pour une tuile, on dépose une demande.
static bool SurReglagesFermes(int /*numero*/)
{
    return DeposerDemande(kDemandeReglages);
}

// Écrit les réglages en mémoire permanente et met à jour la copie que lit la page web.
static void PublierReglagesWeb();   // écrite plus bas, avec le réveil
static void EnregistrerReglages()
{
    nvs_handle_t memoire;
    if (nvs_open("companion", NVS_READWRITE, &memoire) == ESP_OK)
    {
        nvs_set_i32(memoire, "set_vol", reglages.volume);
        nvs_set_i32(memoire, "set_bri", reglages.brightness);
        nvs_set_i32(memoire, "set_idle", reglages.idleSeconds);
        nvs_set_i32(memoire, "set_auto", reglages.autoStandby ? 1 : 0);
        nvs_set_i32(memoire, "set_off", reglages.offSeconds);
        nvs_set_i32(memoire, "set_move", reglages.wakeOnMotion ? 1 : 0);
        nvs_set_i32(memoire, "set_flip", reglages.flipped ? 1 : 0);
        nvs_set_i32(memoire, "set_quote", reglages.quotes ? 1 : 0);
        nvs_set_i32(memoire, "set_greet", reglages.greetings ? 1 : 0);
        nvs_commit(memoire);
        nvs_close(memoire);
    }

    PublierReglagesWeb();
    printf("REGLAGES|enregistres|volume %d|luminosite %d|veille %d s|veille auto %d|extinction %d s|mouvement %d|"
           "citations %d|accueil %d\n",
           reglages.volume, reglages.brightness, reglages.idleSeconds, reglages.autoStandby ? 1 : 0,
           reglages.offSeconds, reglages.wakeOnMotion ? 1 : 0, reglages.quotes ? 1 : 0, reglages.greetings ? 1 : 0);
}

static void OuvrirReglages()
{
    reglagesOuverts = true;
    // La dernière ligne du panneau montre l'adresse de la page web (vide sans Wi-Fi) et
    // ouvre son code QR.
    ecran.ShowSettings(reglages, SurVolume, SurReglagesFermes, kDemandeReglages, AccesWeb());
    printf("REGLAGES|ouverts\n");
}

// Le panneau se referme (bouton « Fermer », ou mise en veille) : on lit ce que l'écran
// montre, on l'applique, et on ne l'écrit en mémoire permanente que si quelque chose a changé.
static void FermerReglages()
{
    if (!reglagesOuverts)
    {
        return;
    }

    reglagesOuverts = false;
    ecran.HideSettings();
    const companion::ui::CompanionScreen::Settings choisis = ecran.CurrentSettings();
    const bool change = choisis.volume != reglages.volume || choisis.brightness != reglages.brightness ||
                        choisis.idleSeconds != reglages.idleSeconds || choisis.autoStandby != reglages.autoStandby ||
                        choisis.offSeconds != reglages.offSeconds || choisis.wakeOnMotion != reglages.wakeOnMotion ||
                        choisis.quotes != reglages.quotes || choisis.greetings != reglages.greetings ||
                        choisis.flipped != reglages.flipped;
    reglages = choisis;
    AppliquerReglages();
    if (!change)
    {
        return;
    }

    EnregistrerReglages();
}

// ---------------------------------------------------------------------------
// L'économie d'écran, appelée une fois par seconde : compare le temps passé sans demande
// ni mouvement aux délais des réglages et atténue, éteint ou rallume l'écran. Voir
// NiveauEcran.
// ---------------------------------------------------------------------------
static void SuivreSommeilEcran()
{
    // 0. Le détecteur de mouvement. Poll() est appelé à chaque passage, même si sa réponse
    //    n'est pas écoutée : c'est lui qui remet le drapeau à zéro. Le détecteur tient son
    //    signal plusieurs secondes et le relance tant que l'on bouge : pour ne pas remplir
    //    les logs, une ligne n'est écrite qu'au premier mouvement après 10 secondes de calme.
    const int64_t maintenant = esp_timer_get_time();
    if (mouvement.Poll() && maintenant >= kMouvementStabilisationUs)
    {
        if (dernierMouvementUs < 0 || maintenant - dernierMouvementUs > 10 * 1000000LL)
        {
            printf("MOUVEMENT|vu|%d s sans demande\n", secondesSansDemande);
        }
        // Premier mouvement depuis le démarrage, ou après un long calme : quelqu'un arrive.
        if (dernierMouvementUs < 0 || maintenant - dernierMouvementUs >= kAbsenceAvantArriveeUs)
        {
            arriveeVue = true;
        }
        dernierMouvementUs = maintenant;
    }

    // Le temps écoulé depuis le dernier signe de vie : une demande, ou un mouvement si le
    // réglage « Réveil au mouvement » est en service. C'est lui que l'on compare aux délais.
    // Le détecteur compte de jour comme de nuit.
    const bool nuit = EstLaNuit();
    static bool nuitAnnoncee = false;
    if (nuit != nuitAnnoncee)
    {
        nuitAnnoncee = nuit;
        printf("NUIT|%s\n", nuit ? "debut" : "fin");
    }

    int inactivite = secondesSansDemande;
    if (reglages.wakeOnMotion && dernierMouvementUs >= 0)
    {
        inactivite = std::min(inactivite, static_cast<int>((maintenant - dernierMouvementUs) / 1000000));
    }

    // 1. Un doigt a rallumé l'écran : l'écran a réagi tout seul, sans attendre cette
    //    tâche. On se remet d'accord avec lui et on repart pour un tour.
    if (niveauEcran != NiveauEcran::Normal && !ecran.InStandby())
    {
        secondesSansDemande = 0;
        if (enVeille)
        {
            ecran.SetFace(Face::Serene);
        }
        QuitterVeille();
        return;
    }

    // 2. Le niveau voulu à cet instant. Pas de sommeil pendant un Pomodoro (on regarde le
    //    temps restant), ni pendant les copies d'écran.
    NiveauEcran voulu = NiveauEcran::Normal;
    if (reglages.autoStandby && !pomodoro.Running() && !kEssaiCaptures)
    {
        const int horlogeApres = SommeilApresSecondes();
        const int attenuationApres =
            horlogeApres > 0 ? horlogeApres + kAttenuationApresHorloge : kAttenuationSansHorloge;
        if (reglages.offSeconds > 0 && inactivite >= reglages.offSeconds)
        {
            voulu = NiveauEcran::Eteint;
        }
        else if (inactivite >= attenuationApres)
        {
            voulu = NiveauEcran::Attenue;
        }
    }

    // La nuit, l'écran s'éteint vite, quels que soient les délais des réglages (et même si
    // la veille automatique est coupée).
    if (nuit && !pomodoro.Running() && !kEssaiCaptures && inactivite >= kExtinctionNuitSecondes)
    {
        voulu = NiveauEcran::Eteint;
    }

    if (voulu == niveauEcran)
    {
        return;
    }

    if (voulu == NiveauEcran::Normal)
    {
        // Un mouvement vient de rallumer l'écran (ou un Pomodoro a commencé). Si la carte
        // est en veille, l'horloge avait pu être retirée à l'extinction : on la remet tout
        // de suite, pour ne pas montrer les tuiles pendant une seconde.
        niveauEcran = NiveauEcran::Normal;
        ecran.LeaveStandby();
        if (enVeille)
        {
            AfficherVeille();
        }
        printf("SOMMEIL|ecran rallume\n");
        return;
    }

    // 3. On atténue ou on éteint. Le panneau des réglages, s'il était resté ouvert, se
    //    referme en gardant ce qui a été choisi. Écran éteint, l'horloge de veille est
    //    retirée : inutile de faire tourner ses aiguilles dans le noir.
    FermerReglages();
    niveauEcran = voulu;
    if (voulu == NiveauEcran::Eteint)
    {
        texteVeille.clear();
        ecran.HideIdleClock();
    }

    ecran.EnterStandby(voulu == NiveauEcran::Eteint, SurReveil, kDemandeReveil);
    printf("SOMMEIL|ecran %s|%d s sans demande|%d s sans signe de vie\n",
           voulu == NiveauEcran::Eteint ? "eteint" : "attenue", secondesSansDemande, inactivite);
}

// ---------------------------------------------------------------------------
// Les prévisions : les 24 prochaines heures et trois jours, donnés par Open-Meteo.
// Le code met les nombres en forme et l'écran les dessine ; le modèle ajoute une phrase
// de commentaire au bas du panneau.
// ---------------------------------------------------------------------------

// Le mot du modèle (« pluie ») avec sa majuscule, pour le tableau des jours.
static const char* MotMeteo(const char* sorte)
{
    const std::string_view mot = sorte;
    return mot == "soleil" ? "Soleil" : mot == "nuages" ? "Nuages" : mot == "pluie" ? "Pluie" :
           mot == "neige" ? "Neige" : mot == "orage" ? "Orage" : mot == "brouillard" ? "Brouillard" : "";
}

// La tendance du baromètre en clair, pour l'écran : « baisse », « stable »… Chaîne vide
// tant qu'elle n'est pas connue.
static const char* MotTendance(companion::sensors::PressureTendency tendance)
{
    using companion::sensors::PressureTendency;
    switch (tendance)
    {
        case PressureTendency::FallingFast: return "forte baisse";
        case PressureTendency::Falling:     return "baisse";
        case PressureTendency::Steady:      return "stable";
        case PressureTendency::Rising:      return "hausse";
        case PressureTendency::RisingFast:  return "forte hausse";
        default:                            return "";
    }
}

static void AfficherPrevisions(AgentRuntime& agent)
{
    using companion::ui::CompanionScreen;
    using companion::wifi::Forecast;

    // Les prévisions viennent d'Internet : sans Wi-Fi, ou si le service ne répond pas, la
    // carte le dit par une phrase du code (une à deux secondes d'attente la première fois).
    Forecast previsions;
    if (!reseau.IsConnected() || !meteo.GetForecast(previsions))
    {
        ecran.ShowPhrase(reseau.IsConnected() ? "Je n'arrive pas \xC3\xA0 obtenir les pr\xC3\xA9visions."
                                              : "Il me faut le Wi-Fi pour les pr\xC3\xA9visions.");
        ecran.SetFace(Face::Worried);
        tuileAffichee = kTuilePrevisions;
        ecran.ShowCaption(Legende());
        ecran.SetSelectedTile(tuileAffichee);
        printf("PREVISIONS|indisponibles\n");
        return;
    }

    // "static" : les tableaux vivent hors de la pile de la tâche.
    static int32_t temperatures[Forecast::kHours];
    static int32_t pluies[Forecast::kHours];
    int froid = INT32_MAX;
    int chaud = INT32_MIN;
    int pluieMax = 0;
    for (int i = 0; i < previsions.hourCount; i++)
    {
        temperatures[i] = previsions.temperatureTenths[i];
        pluies[i] = previsions.rainPercent[i];
        froid = std::min(froid, previsions.temperatureTenths[i]);
        chaud = std::max(chaud, previsions.temperatureTenths[i]);
        pluieMax = std::max(pluieMax, previsions.rainPercent[i]);
    }

    // Les légendes des deux graphiques, écrites côte à côte : elles doivent rester courtes.
    // Les températures sont en dixièmes de degré : on les arrondit à l'entier pour
    // l'affichage (lround : au plus proche).
    char titreTemperature[64];
    snprintf(titreTemperature, sizeof(titreTemperature), "Temp\xC3\xA9rature \xC2\xB7 %ld\xC2\xB0 \xC3\xA0 %ld\xC2\xB0",
             std::lround(froid / 10.0), std::lround(chaud / 10.0));
    char titrePluie[64];
    if (pluieMax == 0)
    {
        snprintf(titrePluie, sizeof(titrePluie), "Pluie \xC2\xB7 aucune");
    }
    else
    {
        snprintf(titrePluie, sizeof(titrePluie), "Pluie \xC2\xB7 %d %% max", pluieMax);
    }

    // Les heures écrites sous les graphiques : quatre repères, un toutes les six heures.
    std::string heures[CompanionScreen::kForecastTicks];
    for (int i = 0; i < CompanionScreen::kForecastTicks; i++)
    {
        const int heure = (previsions.firstHour + i * Forecast::kHours / CompanionScreen::kForecastTicks) % 24;
        heures[i] = std::to_string(heure) + " h";
    }

    // Le tableau des jours : « Aujourd'hui », « Demain », puis le nom du jour suivant.
    CompanionScreen::ForecastRow lignes[CompanionScreen::kForecastRows];
    for (int jour = 0; jour < CompanionScreen::kForecastRows; jour++)
    {
        if (jour >= previsions.dayCount)
        {
            continue;   // jour manquant dans la réponse : la ligne reste vide
        }

        const companion::wifi::ForecastDay& prevu = previsions.days[jour];
        lignes[jour].day = jour == 0 ? "Aujourd'hui" : jour == 1 ? "Demain" : horloge.DayName(meteo.UtcOffsetSeconds(), jour);
        if (lignes[jour].day.empty())
        {
            lignes[jour].day = "Dans 2 jours";   // l'heure n'est pas encore connue : pas de nom de jour
        }

        lignes[jour].kind = prevu.kind;   // le mot de météo : l'écran en tire l'icône
        lignes[jour].low = prevu.low;
        lignes[jour].high = prevu.high;
        lignes[jour].rainPercent = prevu.rainPercent;
    }

    const size_t n = static_cast<size_t>(previsions.hourCount);
    // La ligne du baromètre : la pression mesurée par la carte et sa tendance sur trois
    // heures. Sans tendance (première heure après le démarrage), la pression seule ; sans
    // capteur, pas de ligne.
    using companion::sensors::PressureTendency;
    const companion::sensors::PressureTrend& barometre = ambiance.Barometer();
    const PressureTendency tendance = barometre.Tendency();
    CompanionScreen::ForecastBarometer ligneBarometre;
    if (barometre.CurrentHpa() > 0.0f)
    {
        ligneBarometre.pressure = std::to_string(std::lround(barometre.CurrentHpa())) + " hPa";
        ligneBarometre.trend = MotTendance(tendance);
        ligneBarometre.direction =
            tendance == PressureTendency::FallingFast || tendance == PressureTendency::Falling ? -1 :
            tendance == PressureTendency::RisingFast || tendance == PressureTendency::Rising ? 1 : 0;
    }

    // Le commentaire du modèle, écrit au bas du panneau. D'une ouverture à l'autre, il parle
    // de demain (get_forecast), du risque de pluie des prochaines heures (get_rain), puis du
    // baromètre (get_pressure) quand sa tendance est connue. Les deux premiers outils
    // relisent les prévisions que l'on vient d'obtenir : pas de seconde requête.
    static int ouvertures = 0;
    const int sujets = tendance == companion::sensors::PressureTendency::Unknown ? 2 : 3;
    const int sujet = ouvertures++ % sujets;
    const char* demande = sujet == 0 ? "<intent=prevision>" : sujet == 1 ? "<intent=parapluie>" : "<intent=barometre>";
    const uint64_t graine = static_cast<uint64_t>(esp_timer_get_time()) | 1;
    const AgentAnswer commentaire = LancerAgent(agent, demande, graine);
    if (!commentaire.success)
    {
        ESP_LOGW(TAG, "Commentaire des previsions refuse : %s", commentaire.problem.c_str());
    }

    const std::string pied = commentaire.success ? commentaire.text : std::string("Touche l'\xC3\xA9" "cran pour revenir.");
    ecran.ShowForecast(meteo.City(), titreTemperature, std::span<const int32_t>(temperatures, n), titrePluie,
                       std::span<const int32_t>(pluies, n), heures, lignes, ligneBarometre, pied, SurReveil,
                       kDemandeReveil);
    printf("TUILE|%s|%s|%d outil(s)\n", commentaire.transcript.c_str(), pied.c_str(), commentaire.toolCalls);

    // Le log ne contient ni la ville ni la position.
    printf("PREVISIONS|%d heures a partir de %d h|%s|%s", previsions.hourCount, previsions.firstHour, titreTemperature,
           titrePluie);
    for (int jour = 0; jour < previsions.dayCount; jour++)
    {
        printf("|%s %s %d/%d %d %%", lignes[jour].day.c_str(), MotMeteo(lignes[jour].kind.c_str()), lignes[jour].low,
               lignes[jour].high, lignes[jour].rainPercent);
    }
    printf("|barometre %s %s\n", ligneBarometre.pressure.c_str(), ligneBarometre.trend.c_str());
}

// ---------------------------------------------------------------------------
// Les courbes : température, humidité et mesure de gaz des dernières 24 heures.
// Aucun modèle ici : le code prépare trois tableaux et l'écran les dessine.
// ---------------------------------------------------------------------------
static void AfficherCourbes()
{
    using companion::sensors::EnvironmentHistory;
    using companion::ui::CompanionScreen;

    // "static" : ces tableaux (3,5 Ko en tout) vivent hors de la pile de la tâche.
    static int32_t temperatures[EnvironmentHistory::kCapacity];
    static int32_t humidites[EnvironmentHistory::kCapacity];
    static int32_t gaz[EnvironmentHistory::kCapacity];
    static int32_t pressions[EnvironmentHistory::kCapacity];

    // L'historique peut contenir des mesures relues dans le journal après un redémarrage,
    // donc plus vieilles que 24 heures si la carte est restée éteinte longtemps : on les
    // laisse de côté. Cela demande de connaître l'heure ; une mesure sans date (prise sans
    // Wi-Fi) est gardée, faute de pouvoir dire son âge.
    const uint32_t maintenant = horloge.IsSet() ? static_cast<uint32_t>(time(nullptr)) : 0;
    const uint32_t limite = maintenant > 24 * 3600 ? maintenant - 24 * 3600 : 0;

    int nombre = 0;
    uint32_t premiereDate = 0;   // la date de la plus ancienne mesure dessinée (0 = inconnue)
    uint32_t derniereDate = 0;   // celle de la plus récente
    for (int i = 0; i < historique.Count(); i++)
    {
        const companion::sensors::HistorySample& releve = historique.At(i);
        if (releve.epochSeconds != 0 && releve.epochSeconds < limite)
        {
            continue;   // trop vieille
        }

        if (nombre == 0)
        {
            premiereDate = releve.epochSeconds;
        }
        derniereDate = releve.epochSeconds;

        temperatures[nombre] = releve.temperatureTenths;
        humidites[nombre] = releve.humidity;
        // 0 = pas de mesure de gaz à ce moment-là : un trou dans la courbe.
        gaz[nombre] = releve.gasHundredOhms > 0 ? releve.gasHundredOhms : CompanionScreen::kNoValue;
        pressions[nombre] = releve.pressureTenths > 0 ? releve.pressureTenths : CompanionScreen::kNoValue;
        nombre++;
    }

    // Le plus petit et le plus grand d'un tableau, en ignorant les trous.
    const auto bornes = [nombre](const int32_t* valeurs, int32_t& mini, int32_t& maxi) {
        mini = INT32_MAX;
        maxi = INT32_MIN;
        for (int i = 0; i < nombre; i++)
        {
            if (valeurs[i] != CompanionScreen::kNoValue)
            {
                mini = std::min(mini, valeurs[i]);
                maxi = std::max(maxi, valeurs[i]);
            }
        }
        return mini <= maxi;   // false : aucune valeur
    };

    // Les titres : la dernière valeur, puis l'étendue. snprintf écrit dans un tableau de
    // caractères sans jamais le déborder. « ° » = C2 B0, « · » = C2 B7, « à » = C3 A0.
    char titre[4][80] = {"Temp\xC3\xA9rature", "Humidit\xC3\xA9", "Air", "Pression"};
    int32_t mini = 0;
    int32_t maxi = 0;
    if (nombre > 0 && bornes(temperatures, mini, maxi))
    {
        const int32_t t = temperatures[nombre - 1];
        snprintf(titre[0], sizeof(titre[0]), "Temp\xC3\xA9rature \xC2\xB7 %d,%d\xC2\xB0 (de %d,%d\xC2\xB0 \xC3\xA0 %d,%d\xC2\xB0)",
                 static_cast<int>(t / 10), static_cast<int>(t % 10), static_cast<int>(mini / 10),
                 static_cast<int>(mini % 10), static_cast<int>(maxi / 10), static_cast<int>(maxi % 10));
    }

    if (nombre > 0 && bornes(humidites, mini, maxi))
    {
        snprintf(titre[1], sizeof(titre[1]), "Humidit\xC3\xA9 \xC2\xB7 %d %% (de %d \xC3\xA0 %d %%)",
                 static_cast<int>(humidites[nombre - 1]), static_cast<int>(mini), static_cast<int>(maxi));
    }

    if (nombre > 0 && bornes(gaz, mini, maxi))
    {
        // La mesure de gaz, en kilo-ohms (centaines d'ohms / 10). Plus haut = air plus propre.
        // « kilo-ohms » en toutes lettres : la police de l'écran n'a pas le symbole oméga.
        snprintf(titre[2], sizeof(titre[2]), "Air \xC2\xB7 de %d \xC3\xA0 %d kilo-ohms (haut = propre)",
                 static_cast<int>(mini / 10), static_cast<int>(maxi / 10));
    }

    if (nombre > 0 && bornes(pressions, mini, maxi))
    {
        // En hectopascals entiers (dixièmes arrondis). La dernière valeur connue est
        // cherchée en remontant : la toute dernière mesure peut être absente.
        int32_t derniere = maxi;
        for (int i = nombre - 1; i >= 0; i--)
        {
            if (pressions[i] != CompanionScreen::kNoValue)
            {
                derniere = pressions[i];
                break;
            }
        }
        snprintf(titre[3], sizeof(titre[3]), "Pression \xC2\xB7 %d hPa (de %d \xC3\xA0 %d)",
                 static_cast<int>((derniere + 5) / 10), static_cast<int>((mini + 5) / 10),
                 static_cast<int>((maxi + 5) / 10));
    }

    // La durée couverte par les courbes. Si la première et la dernière mesure ont une
    // date, c'est leur écart : il compte aussi le temps où la carte était éteinte. Sinon,
    // on compte une période par mesure.
    int minutes = nombre > 1 ? (nombre - 1) * kHistoriquePeriodeSecondes / 60 : 0;
    if (nombre > 1 && premiereDate != 0 && derniereDate > premiereDate)
    {
        minutes = static_cast<int>((derniereDate - premiereDate) / 60);
    }
    char pied[80];
    if (nombre < 2)
    {
        snprintf(pied, sizeof(pied), "Pas encore assez de mesures");
    }
    else if (minutes < 60)
    {
        snprintf(pied, sizeof(pied), "Depuis %d min", minutes);
    }
    else
    {
        snprintf(pied, sizeof(pied), "Depuis %d h %02d", minutes / 60, minutes % 60);
    }

    // std::span{tableau, n} : une vue sur les n premières cases, sans copie.
    const size_t n = static_cast<size_t>(nombre);
    const CompanionScreen::Curve courbes[CompanionScreen::kCurves] = {
        {titre[0], std::span<const int32_t>(temperatures, n)},
        {titre[1], std::span<const int32_t>(humidites, n)},
        {titre[2], std::span<const int32_t>(gaz, n)},
        {titre[3], std::span<const int32_t>(pressions, n)},
    };
    // Le titre annonce la durée réellement couverte : « 24 heures » serait faux tant que
    // la carte n'a pas mesuré pendant une journée entière.
    char titrePanneau[40];
    // Arrondie à l'heure la plus proche : 1 h 58 s'annonce « 2 heures », pas « 1 heure ».
    const int heures = (minutes + 30) / 60;
    if (nombre < 2)
    {
        snprintf(titrePanneau, sizeof(titrePanneau), "Courbes");
    }
    else if (minutes < 60)
    {
        snprintf(titrePanneau, sizeof(titrePanneau), "Derni\xC3\xA8res %d minutes", std::max(minutes, 2));
    }
    else if (heures < 2)
    {
        snprintf(titrePanneau, sizeof(titrePanneau), "Derni\xC3\xA8re heure");
    }
    else
    {
        snprintf(titrePanneau, sizeof(titrePanneau), "Derni\xC3\xA8res %d heures", std::min(heures, 24));
    }

    ecran.ShowCurves(titrePanneau, courbes, pied, SurReveil, kDemandeReveil);
    printf("COURBES|%d mesure(s)|%s|%s|%s|%s\n", nombre, titre[0], titre[1], titre[2], titre[3]);
}

// ---------------------------------------------------------------------------
// Le rappel « fenêtre ouverte » : deux notes, puis la carte se pose elle-même la demande
// « fenetre », et le modèle formule le rappel. La demande porte tout ce qu'il lui faut :
//   depuis : « quart » au premier rappel (15 minutes), « demi » au second (30 minutes) ;
//   temp   : la température de la pièce, ramenée dans la plage que le modèle connaît.
// Le modèle n'appelle donc aucun outil.
// ---------------------------------------------------------------------------
static void AfficherRappelFenetre(LlmEngine& moteur, AgentRuntime& agent)
{
    const char* depuis = fenetre.OpenMinutes() < 25 ? "quart" : "demi";
    const int degres = std::clamp(derniereMesure.temperature, 5, 40);
    const std::string demande =
        std::string("<intent=fenetre;depuis=") + depuis + ";temp=" + std::to_string(degres) + ">";

    sons.Play(companion::audio::Sound::AirAlert);
    QuitterVeille();
    secondesSansDemande = 0;   // la phrase reste à l'écran avant le retour de l'horloge
    tuileAffichee = kTuileAir;
    printf("FENETRE|demande|%s\n", demande.c_str());
    TraiterDemande(moteur, agent, demande, esp_timer_get_time());
    // Rien à rejouer : un rappel redonné plus tard, avec ces valeurs, serait faux.
    demandeAffichee.clear();
}

// ---------------------------------------------------------------------------
// Appelée environ une fois par seconde par la tâche du LLM quand elle n'a rien à
// faire : surveille le Pomodoro et tient l'écran à jour (tuiles, heure, légende, météo).
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// Le réveil
// ---------------------------------------------------------------------------
// AlarmClock décide quand sonner ; ici on lui donne l'heure chaque seconde, on joue la
// mélodie, on montre l'écran de sonnerie et on garde le réglage en mémoire permanente.
// Le réglage se change à deux endroits : le panneau de la carte (un appui sur l'heure de
// la barre d'état) et la page web.
static companion::tools::AlarmClock alarme;
static bool alarmeEnReglage = false;   // true : le panneau du réveil a été ouvert, son contenu reste à relire
static bool alarmeASauver = false;     // true : le réglage a changé depuis sa dernière écriture en mémoire

// L'heure locale, en secondes depuis 1970 : l'heure universelle plus le décalage du lieu
// (voir AlarmClock.h). false tant que la carte ne connaît pas l'heure : elle n'a pas de
// pile, l'heure et le décalage lui viennent du Wi-Fi.
static bool HeureLocale(int64_t& secondes)
{
    if (!horloge.IsSet() || !meteo.UtcOffsetKnown())
    {
        return false;
    }

    secondes = static_cast<int64_t>(time(nullptr)) + meteo.UtcOffsetSeconds();
    return true;
}

// La phrase qui annonce la prochaine sonnerie d'un réglage : « Prochaine sonnerie : demain
// à 07:00 ». Sert au panneau de la carte et à la page web (qui peut l'appeler depuis sa
// propre tâche : la fonction ne modifie rien).
static std::string TexteProchaineSonnerie(const companion::tools::AlarmSettings& reglage)
{
    if (!reglage.enabled)
    {
        return "R\xC3\xA9veil d\xC3\xA9sactiv\xC3\xA9";
    }
    if ((reglage.days & 0x7F) == 0)
    {
        return "Aucun jour choisi";
    }

    int64_t maintenant = 0;
    if (!HeureLocale(maintenant))
    {
        return "Heure inconnue : le r\xC3\xA9veil attend le Wi-Fi";
    }

    // Un réveil de passage, pour lui poser la question sans toucher au vrai.
    companion::tools::AlarmClock essai;
    essai.Set(reglage);
    int64_t prochaine = 0;
    if (!essai.Next(maintenant, prochaine))
    {
        return "";
    }

    static const char* const kJours[7] = {"lundi", "mardi", "mercredi", "jeudi", "vendredi", "samedi", "dimanche"};
    const int64_t dansJours = prochaine / 86400 - maintenant / 86400;
    const char* jour = dansJours == 0 ? "aujourd'hui" : dansJours == 1 ? "demain" :
                       kJours[companion::tools::AlarmClock::Weekday(prochaine)];
    char texte[64];
    snprintf(texte, sizeof(texte), "Prochaine sonnerie : %s \xC3\xA0 %02d:%02d", jour, reglage.hour, reglage.minute);
    return texte;
}

// Recopie les réglages en vigueur pour la page web (qui les lit depuis sa propre tâche).
static void PublierReglagesWeb()
{
    companion::web::WebSettings copie;
    copie.name = NomCarte();
    copie.volume = reglages.volume;
    copie.brightness = reglages.brightness;
    copie.idleSeconds = reglages.idleSeconds;
    copie.autoStandby = reglages.autoStandby;
    copie.offSeconds = reglages.offSeconds;
    copie.wakeOnMotion = reglages.wakeOnMotion;
    copie.flipped = reglages.flipped;
    copie.greetings = reglages.greetings;
    copie.quotes = reglages.quotes;
    copie.faceMood = humeurVisage;
    copie.nightEnabled = nuitActive;
    copie.nightFrom = nuitDebut;
    copie.nightTo = nuitFin;
    copie.alarmEnabled = alarme.Settings().enabled;
    copie.alarmHour = alarme.Settings().hour;
    copie.alarmMinute = alarme.Settings().minute;
    copie.alarmDays = alarme.Settings().days;

    std::lock_guard<std::mutex> verrou(verrouEtat);
    reglagesWeb = copie;
}

void SourceWeb::Settings(companion::web::WebSettings& settings, std::string& alarmHint)
{
    {
        // Un changement demandé par la page et pas encore appliqué compte déjà : la page
        // doit voir ce qu'elle vient d'envoyer.
        std::lock_guard<std::mutex> verrou(verrouEtat);
        settings = changementWeb.has_value() ? *changementWeb : reglagesWeb;
    }

    companion::tools::AlarmSettings reglage;
    reglage.enabled = settings.alarmEnabled;
    reglage.hour = settings.alarmHour;
    reglage.minute = settings.alarmMinute;
    reglage.days = static_cast<uint8_t>(settings.alarmDays);
    alarmHint = TexteProchaineSonnerie(reglage);
}

void SourceWeb::Change(const companion::web::WebSettings& settings)
{
    // La tâche du serveur web ne touche ni à l'écran ni au réveil : elle dépose sa demande,
    // que la tâche principale appliquera à son prochain passage (moins d'une seconde).
    std::lock_guard<std::mutex> verrou(verrouEtat);
    changementWeb = settings;
}

// Le réglage du réveil en mémoire permanente.
static void ChargerAlarme()
{
    companion::tools::AlarmSettings reglage;
    nvs_handle_t memoire;
    if (nvs_open("companion", NVS_READONLY, &memoire) == ESP_OK)
    {
        int32_t valeur = 0;
        if (nvs_get_i32(memoire, "alm_on", &valeur) == ESP_OK)
        {
            reglage.enabled = valeur != 0;
        }
        if (nvs_get_i32(memoire, "alm_h", &valeur) == ESP_OK)
        {
            reglage.hour = valeur;
        }
        if (nvs_get_i32(memoire, "alm_m", &valeur) == ESP_OK)
        {
            reglage.minute = valeur;
        }
        if (nvs_get_i32(memoire, "alm_days", &valeur) == ESP_OK)
        {
            reglage.days = static_cast<uint8_t>(valeur);
        }

        nvs_close(memoire);
    }

    alarme.Set(reglage);   // ramène l'heure et la minute dans leurs bornes
    printf("REVEIL|charge|%s|%02d:%02d|jours %d\n", alarme.Settings().enabled ? "actif" : "coupe", alarme.Settings().hour,
           alarme.Settings().minute, alarme.Settings().days);
}

static void EnregistrerAlarme()
{
    alarmeASauver = false;
    nvs_handle_t memoire;
    if (nvs_open("companion", NVS_READWRITE, &memoire) == ESP_OK)
    {
        nvs_set_i32(memoire, "alm_on", alarme.Settings().enabled ? 1 : 0);
        nvs_set_i32(memoire, "alm_h", alarme.Settings().hour);
        nvs_set_i32(memoire, "alm_m", alarme.Settings().minute);
        nvs_set_i32(memoire, "alm_days", alarme.Settings().days);
        nvs_commit(memoire);
        nvs_close(memoire);
    }

    printf("REVEIL|enregistre|%s|%02d:%02d|jours %d\n", alarme.Settings().enabled ? "actif" : "coupe",
           alarme.Settings().hour, alarme.Settings().minute, alarme.Settings().days);
}

static bool MemeAlarme(const companion::tools::AlarmSettings& a, const companion::tools::AlarmSettings& b)
{
    return a.enabled == b.enabled && a.hour == b.hour && a.minute == b.minute && a.days == b.days;
}

// Met un réglage en vigueur : le réveil, la cloche de la barre d'état, la copie pour la
// page web. Sans effet si rien ne change (une sonnerie en cours n'est alors pas coupée).
static void AppliquerAlarme(const companion::tools::AlarmSettings& reglage)
{
    if (MemeAlarme(reglage, alarme.Settings()))
    {
        return;
    }

    const bool sonnait = alarme.Ringing();
    alarme.Set(reglage);
    alarmeASauver = true;
    if (sonnait)
    {
        // Set() fait taire une sonnerie en cours : son écran et sa mélodie s'en vont avec.
        ecran.HideRinging();
        sons.Stop();
    }
    ecran.SetAlarmArmed(alarme.Settings().enabled && alarme.Settings().days != 0);
    PublierReglagesWeb();
}

// Tâche LVGL : un bouton du panneau du réveil ou de l'écran de sonnerie. Comme pour une
// tuile, on ne fait que déposer une demande ; "numero" dit laquelle.
static bool SurAlarme(int numero)
{
    return DeposerDemande(numero);
}

static companion::ui::CompanionScreen::Alarm AlarmePourEcran()
{
    companion::ui::CompanionScreen::Alarm vue;
    vue.enabled = alarme.Settings().enabled;
    vue.hour = alarme.Settings().hour;
    vue.minute = alarme.Settings().minute;
    vue.days = alarme.Settings().days;
    return vue;
}

// On a touché l'heure de la barre d'état : le panneau du réveil s'ouvre sur le réglage en vigueur.
static void OuvrirAlarme()
{
    alarmeEnReglage = true;
    ecran.ShowAlarm(AlarmePourEcran(), SurAlarme, kDemandeAlarmeChange, kDemandeAlarmeFermer);
    ecran.SetAlarmHint(TexteProchaineSonnerie(alarme.Settings()));
    printf("REVEIL|panneau ouvert\n");
}

// Relit ce que montre le panneau du réveil et le met en vigueur. Appelée à chaque
// changement, à la fermeture, et une fois par seconde tant que le panneau est ouvert (une
// demande peut se perdre si la file est pleine : ce passage régulier la rattrape).
// Le réglage n'est écrit en mémoire permanente qu'une fois le panneau refermé.
static void SynchroniserAlarme()
{
    if (!alarmeEnReglage)
    {
        return;
    }

    const companion::ui::CompanionScreen::Alarm vue = ecran.CurrentAlarm();
    companion::tools::AlarmSettings reglage;
    reglage.enabled = vue.enabled;
    reglage.hour = vue.hour;
    reglage.minute = vue.minute;
    reglage.days = vue.days;
    AppliquerAlarme(reglage);
    ecran.SetAlarmHint(TexteProchaineSonnerie(alarme.Settings()));

    if (!ecran.AlarmShown())
    {
        alarmeEnReglage = false;
        if (alarmeASauver)
        {
            EnregistrerAlarme();
        }
    }
}

// Une fois par seconde : donne l'heure au réveil et fait ce qu'il dit.
static void SuivreAlarme()
{
    int64_t maintenant = 0;
    if (!HeureLocale(maintenant))
    {
        return;   // pas d'heure, pas de réveil
    }

    static int silence = 0;   // secondes écoulées depuis la fin de la mélodie
    using companion::tools::AlarmEvent;
    const AlarmEvent evenement = alarme.Update(maintenant);
    if (evenement == AlarmEvent::Ring)
    {
        // L'écran se rallume s'il dormait, et l'écran de sonnerie passe devant tout.
        QuitterVeille();
        ecran.ShowRinging(horloge.FormatTime(meteo.UtcOffsetSeconds()), horloge.FormatDate(meteo.UtcOffsetSeconds()),
                          SurAlarme, kDemandeAlarmeArret, kDemandeAlarmeReport);
        silence = 2;   // la mélodie part tout de suite
        printf("REVEIL|sonne|%s\n", horloge.FormatTime(meteo.UtcOffsetSeconds()).c_str());
    }
    else if (evenement == AlarmEvent::Timeout)
    {
        ecran.HideRinging();
        sons.Stop();
        printf("REVEIL|arret sans reponse\n");
    }

    if (alarme.Ringing())
    {
        // La mélodie dure douze secondes : on la relance deux secondes après sa fin.
        // Tant que le réveil sonne, l'écran ne retourne pas en veille.
        secondesSansDemande = 0;
        silence = sons.Busy() ? 0 : silence + 1;
        if (silence >= 2)
        {
            silence = 0;
            sons.Play(companion::audio::Sound::Alarm);
        }
    }
}

// On a touché « Arrêter » ou « Reporter de 10 minutes » sur l'écran de sonnerie.
static void RepondreAlarme(bool reporter)
{
    int64_t maintenant = 0;
    if (reporter && HeureLocale(maintenant))
    {
        alarme.Snooze(maintenant);
    }
    else
    {
        alarme.Stop();
    }

    ecran.HideRinging();
    sons.Stop();   // la mélodie se tait tout de suite, sans aller au bout
    printf("REVEIL|%s\n", reporter ? "reporte de 10 min" : "arrete");
}

// Le nom de la carte vient de changer : on le garde, et la carte répond tout de suite à sa
// nouvelle adresse (nom.local).
// ---------------------------------------------------------------------------
// Le point d'accès
// ---------------------------------------------------------------------------

// Recopie l'état du Wi-Fi pour la page web. "essai" : le résultat d'une tentative de
// connexion demandée par la page ; nullptr = ne pas y toucher.
static void PublierWifiWeb(const char* essai = nullptr)
{
    // Le code QR du réseau de la carte, pour la page web : le même texte que celui de
    // l'écran. Il n'est recalculé que si ce texte change (nom de la carte, réseau créé
    // ou supprimé), pas à chaque seconde.
    static std::string texteCode;
    static std::string casesCode;
    static int coteCode = 0;
    const std::string voulu = pointAccesActif
        ? "WIFI:T:WPA;S:" + NomCarte() + ";P:" + motDePassePointAcces + ";;" : "";
    if (voulu != texteCode)
    {
        texteCode = voulu;
        casesCode = voulu.empty() ? "" : companion::ui::QrMatrix(voulu, coteCode);
        if (casesCode.empty())
        {
            coteCode = 0;
        }
    }

    std::lock_guard<std::mutex> verrou(verrouEtat);
    etatWifiWeb.accessPoint = pointAccesActif;
    etatWifiWeb.accessPointPassword = pointAccesActif ? motDePassePointAcces : "";
    etatWifiWeb.qrCells = casesCode;
    etatWifiWeb.qrSize = coteCode;
    etatWifiWeb.connected = reseau.IsConnected();
    etatWifiWeb.network = etatWifiWeb.connected ? reseau.Ssid() : "";
    etatWifiWeb.address = reseau.IpAddress();
    if (essai != nullptr)
    {
        etatWifiWeb.attempt = essai;
    }
}

// Retrouve le mot de passe du réseau de la carte, ou le tire au hasard la première fois.
static void PreparerMotDePassePointAcces()
{
    if (!motDePassePointAcces.empty())
    {
        return;
    }

    nvs_handle_t memoire = 0;
    const bool ouverte = nvs_open("companion", NVS_READWRITE, &memoire) == ESP_OK;
    char lu[24] = {};
    size_t taille = sizeof(lu);
    if (ouverte && nvs_get_str(memoire, "ap_pass", lu, &taille) == ESP_OK && strlen(lu) >= 8)
    {
        motDePassePointAcces = lu;
        nvs_close(memoire);
        return;
    }

    // Dix caractères parmi 31 : des minuscules et des chiffres, sans ceux qui se
    // confondent à la lecture (i et l, o et 0, 1). esp_random() lit le générateur de
    // nombres aléatoires matériel de la puce.
    static const char kCaracteres[] = "abcdefghjkmnpqrstuvwxyz23456789";
    for (int i = 0; i < 10; i++)
    {
        motDePassePointAcces += kCaracteres[esp_random() % (sizeof(kCaracteres) - 1)];
    }

    if (ouverte)
    {
        nvs_set_str(memoire, "ap_pass", motDePassePointAcces.c_str());
        nvs_commit(memoire);
        nvs_close(memoire);
    }
}

// Crée le réseau de la carte, avec tout ce qui permet à un téléphone d'y trouver la page.
static void DemarrerPointAcces()
{
    PreparerMotDePassePointAcces();

    // Le réseau porte le nom de la carte : deux cartes voisines créent deux réseaux
    // différents, et l'on sait laquelle on rejoint.
    const std::string nom = NomCarte();
    if (!reseau.StartAccessPoint(nom, motDePassePointAcces))
    {
        printf("POINT_ACCES|refuse\n");
        return;
    }

    pointAccesActif = true;

    // La carte crée son réseau faute d'en avoir un, ou bien en plus du sien parce que la
    // page web l'a demandé. Dans ce second cas Internet est toujours là.
    const bool sansInternet = !reseau.IsConnected();

    // Sans Internet, deux tuiles n'ont rien à montrer : elles sont grisées, plutôt que de
    // répondre « il me faut le Wi-Fi » à chaque appui. Le reste de la carte marche comme
    // d'habitude, et sa page web se consulte par le réseau qu'elle vient de créer.
    if (sansInternet)
    {
        ecran.SetTileEnabled(kTuileMeteo, false);
        ecran.SetTileEnabled(kTuilePrevisions, false);
    }

    // La page web, qui ne tournait pas encore si la carte n'a jamais été connectée.
    if (!serveurWeb.Running())
    {
        serveurWeb.Start(sourceWeb);
    }

    // Les deux pièces qui font s'ouvrir la page toute seule sur le téléphone : le serveur
    // de noms répond « c'est moi » à toute question, et le serveur web renvoie vers la
    // page toute adresse qu'il ne connaît pas.
    const uint8_t adresse[4] = {192, 168, 4, 1};
    serveurNoms.Start(adresse);
    serveurWeb.SetCaptive(true);

    // Phrase écrite par le code : le modèle n'a appris aucune phrase pour cet événement.
    tuileAffichee = kAucuneTuile;
    ecran.ShowCaption("");
    ecran.SetSelectedTile(tuileAffichee);
    ecran.ShowPhrase(sansInternet
        ? "Pas de Wi-Fi : j'ai cr\xC3\xA9\xC3\xA9 mon r\xC3\xA9seau. Pour ma page web : R\xC3\xA9glages, puis Page web."
        : "J'ai cr\xC3\xA9\xC3\xA9 mon r\xC3\xA9seau. Pour le rejoindre : R\xC3\xA9glages, puis Page web.");
    printf("POINT_ACCES|cree|%s\n", nom.c_str());
}

static void ArreterPointAcces()
{
    serveurWeb.SetCaptive(false);
    serveurNoms.Stop();
    reseau.StopAccessPoint();
    pointAccesActif = false;
    ecran.SetTileEnabled(kTuileMeteo, true);   // la carte a un réseau : Internet revient
    ecran.SetTileEnabled(kTuilePrevisions, true);
    printf("POINT_ACCES|arrete\n");
}

// Une fois par seconde : ce que la page web a demandé (l'heure, un réseau à rejoindre),
// puis la décision de créer ou de supprimer le réseau de la carte.
static void SuivrePointAcces()
{
    if (!wifiDemarre.load() || !wifiPret.load())
    {
        return;   // le Wi-Fi démarre encore, ou sa puce ne répond pas
    }

    // On prend les demandes sous verrou, on les traite ensuite sans lui.
    std::optional<HeureWeb> heure;
    std::optional<DemandeWifiWeb> demande;
    {
        std::lock_guard<std::mutex> verrou(verrouEtat);
        heure.swap(heureWeb);     // swap échange les contenus : heureWeb repart vide
        demande.swap(wifiWeb);
    }

    // 1. L'heure du téléphone. Elle ne sert que si la carte n'a pas la sienne : celle
    //    d'Internet, plus sûre, n'est jamais remplacée.
    if (heure.has_value() && !horloge.IsSet())
    {
        horloge.SetManually(heure->secondes);
        if (!meteo.UtcOffsetKnown())
        {
            meteo.SetUtcOffset(heure->decalage);
        }

        printf("HEURE|donnee par la page web\n");
    }

    // 2. Un réseau à rejoindre. La tentative dure jusqu'à vingt secondes, pendant
    //    lesquelles cette tâche ne fait rien d'autre (comme pendant la visée d'un code).
    if (demande.has_value())
    {
        tuileAffichee = kAucuneTuile;
        ecran.ShowCaption("");
        ecran.SetSelectedTile(tuileAffichee);
        ecran.ShowPhrase("Je me connecte au r\xC3\xA9seau " + demande->nom + "...");

        companion::wifi::WifiCredentials identifiants;
        identifiants.ssid = demande->nom;
        identifiants.password = demande->motDePasse;
        identifiants.open = demande->motDePasse.empty();
        const companion::wifi::WifiState etat = reseau.Connect(identifiants);
        const char* resultat = companion::wifi::WifiService::Describe(etat);
        printf("WIFI|connexion par la page|%s\n", resultat);

        if (etat == companion::wifi::WifiState::Connected)
        {
            // Nouveau réseau, donc peut-être nouveau lieu : la position sera redemandée.
            meteo.ForgetLocation();
            // L'écran montre sans doute encore le code QR du réseau de la carte, ouvert
            // depuis les réglages : ce code ne sert plus. On referme le tout (les réglages
            // en cours sont gardés), pour laisser voir la phrase qui annonce la connexion.
            FermerReglages();
            ecran.SetFace(Face::Joyful);
            ecran.ShowPhrase("Je suis connect\xC3\xA9 au r\xC3\xA9seau " + reseau.Ssid() + " !");
        }
        else
        {
            ecran.SetFace(Face::Worried);
            ecran.ShowPhrase(std::string(resultat) + ".");
        }

        // Pour la page : le résultat en un mot qu'elle sait lire (elle écrit le texte).
        using companion::wifi::WifiState;
        PublierWifiWeb(etat == WifiState::Connected ? "connecte"
                       : etat == WifiState::WrongPassword ? "mot_de_passe"
                       : etat == WifiState::NotFound ? "introuvable" : "echec");
    }

    // 3. Créer le réseau de la carte quand elle n'en a aucun ; le supprimer une fois la
    //    carte connectée ailleurs. Si la page a montré le résultat, quatre secondes
    //    suffisent (le temps de lire l'adresse) ; sinon on en laisse vingt, au cas où une
    //    page attendrait encore la réponse. Pendant qu'une connexion est tentée, on ne
    //    touche à rien.
    static int secondesConnecte = 0;
    static int secondesVu = 0;
    static bool refuse = false;   // la puce a refusé une fois : inutile d'insister chaque seconde

    // La page web peut aussi demander ce réseau alors que la carte est connectée : il
    // reste alors en place jusqu'à ce qu'elle demande de le supprimer, ou jusqu'au
    // redémarrage. Sans connexion, la demande de suppression est sans effet : ce réseau
    // est le seul moyen de joindre la carte, elle le recréerait aussitôt.
    const int voulu = pointAccesDemande.exchange(-1);   // exchange : lit la valeur et la remplace
    if (voulu == 1)
    {
        pointAccesForce = true;
        if (!pointAccesActif)
        {
            DemarrerPointAcces();
            pointAccesForce = pointAccesActif;   // refusé par la puce : la demande tombe
        }
        printf("POINT_ACCES|demande par la page web|%s\n", pointAccesActif ? "en place" : "refuse");
    }
    else if (voulu == 0)
    {
        pointAccesForce = false;
        if (pointAccesActif && reseau.IsConnected())
        {
            ArreterPointAcces();
        }
    }

    if (reseau.IsConnected())
    {
        if (pointAccesActif && !pointAccesForce)
        {
            secondesConnecte++;
            secondesVu = resultatVu.load() ? secondesVu + 1 : 0;
            if (secondesVu >= 4 || secondesConnecte >= 20)
            {
                ArreterPointAcces();
            }
        }
    }
    else
    {
        secondesConnecte = 0;
        secondesVu = 0;
        resultatVu.store(false);
        if (!pointAccesActif && !refuse && reseau.State() != companion::wifi::WifiState::Connecting)
        {
            DemarrerPointAcces();
            refuse = !pointAccesActif;
        }
    }

    PublierWifiWeb();
}

static void RenommerCarte(const std::string& nom)
{
    nomCarte = nom;
    if (pointAccesActif)
    {
        // Le réseau créé par la carte porte son nom : il est recréé sous le nouveau.
        reseau.StartAccessPoint(nom, motDePassePointAcces);
    }
    nvs_handle_t memoire;
    if (nvs_open("companion", NVS_READWRITE, &memoire) == ESP_OK)
    {
        nvs_set_str(memoire, "web_name", nom.c_str());
        nvs_commit(memoire);
        nvs_close(memoire);
    }

    const bool pris = nomReseauPret && mdns_hostname_set(nom.c_str()) == ESP_OK;
    {
        std::lock_guard<std::mutex> verrou(verrouEtat);
        etatWeb.name = nom;
    }

    printf("WEB|renommee|%s|nom en .local %s\n", nom.c_str(), pris ? "oui" : "non");
}

// Une fois par seconde : la page web a-t-elle demandé un changement de réglage ? Si oui,
// on l'applique ici, dans la tâche principale, comme si on l'avait fait sur la carte.
// ---------------------------------------------------------------------------
// Le bonjour du matin et le bonsoir
// ---------------------------------------------------------------------------

static void RetenirSalutations();   // écrite juste après

// Au démarrage : relit le jour des derniers saluts (le réglage lui-même est lu avec les autres).
static void ChargerSalutations()
{
    nvs_handle_t memoire;
    if (nvs_open("companion", NVS_READONLY, &memoire) != ESP_OK)
    {
        return;
    }

    nvs_get_i32(memoire, "greet_am", &jourDuBonjour);   // une clé absente laisse -1
    nvs_get_i32(memoire, "greet_pm", &jourDuBonsoir);
    nvs_close(memoire);

    // L'essai repart d'une mémoire vierge et la laisse vierge : les saluts d'essai ne
    // doivent pas priver du vrai bonjour ou du vrai bonsoir du jour.
    if (kEssaiSalutations)
    {
        jourDuBonjour = -1;
        jourDuBonsoir = -1;
        RetenirSalutations();
    }
}

// Écrit le jour des derniers saluts en mémoire permanente.
static void RetenirSalutations()
{
    nvs_handle_t memoire;
    if (nvs_open("companion", NVS_READWRITE, &memoire) != ESP_OK)
    {
        return;
    }

    nvs_set_i32(memoire, "greet_am", jourDuBonjour);
    nvs_set_i32(memoire, "greet_pm", jourDuBonsoir);
    nvs_commit(memoire);
    nvs_close(memoire);
    printf("SALUT|retenu|reglage %d|bonjour jour %d|bonsoir jour %d\n", reglages.greetings ? 1 : 0,
           static_cast<int>(jourDuBonjour), static_cast<int>(jourDuBonsoir));
}

// ---------------------------------------------------------------------------
// Les messages
// ---------------------------------------------------------------------------
static bool messageAffiche = false;        // true : le panneau d'un message est à l'écran
static uint32_t versionMessageAffiche = 0; // la version de la file que montre l'écran

// Nombre de caractères d'un texte en UTF-8 : on compte les octets qui ne sont pas des
// octets « de suite » (ceux-là commencent par les bits 10).
static size_t NombreCaracteres(const std::string& texte)
{
    size_t nombre = 0;
    for (const char c : texte)
    {
        nombre += (static_cast<unsigned char>(c) & 0xC0) != 0x80 ? 1 : 0;
    }

    return nombre;
}

// Les messages ont leur propre partition de mémoire permanente (« messages », voir
// partitions.csv) : avec des dessins, cinq messages peuvent peser une quinzaine de
// kilo-octets, trop pour la partition des réglages. Sur une carte dont la table des
// partitions n'a pas été mise à jour, on se rabat sur celle des réglages : les mots y
// tiennent, un gros dessin peut ne pas être gardé (il reste affiché jusqu'au redémarrage).
static constexpr char kPartitionMessages[] = "messages";
static constexpr size_t kTailleMaxMessages = 24000;   // au-delà, ce qu'on relit n'est pas à nous
static bool partitionMessagesPrete = false;

static bool OuvrirMemoireMessages(nvs_open_mode_t mode, nvs_handle_t* memoire)
{
    const esp_err_t ouverture = partitionMessagesPrete
                                    ? nvs_open_from_partition(kPartitionMessages, "companion", mode, memoire)
                                    : nvs_open("companion", mode, memoire);
    return ouverture == ESP_OK;
}

// Écrit la file en mémoire permanente : un message non lu doit survivre à une coupure.
// "texte" est la file déjà mise en forme (prise sous verrou par l'appelant).
static void EnregistrerMessages(const std::string& texte)
{
    nvs_handle_t memoire;
    if (!OuvrirMemoireMessages(NVS_READWRITE, &memoire))
    {
        return;
    }

    const esp_err_t ecriture = nvs_set_blob(memoire, "msgs", texte.data(), texte.size());
    nvs_commit(memoire);
    nvs_close(memoire);
    if (ecriture != ESP_OK)
    {
        printf("MESSAGE|non garde|%s\n", esp_err_to_name(ecriture));
    }

    // Un firmware d'avant gardait les messages avec les réglages : cette copie est périmée
    // dès la première écriture dans la nouvelle partition. On l'efface une fois.
    static bool ancienneCopieEffacee = false;
    if (partitionMessagesPrete && !ancienneCopieEffacee && nvs_open("companion", NVS_READWRITE, &memoire) == ESP_OK)
    {
        ancienneCopieEffacee = true;
        if (nvs_erase_key(memoire, "msgs") == ESP_OK)
        {
            nvs_commit(memoire);
        }
        nvs_close(memoire);
    }
}

// Relit la file gardée dans une mémoire déjà ouverte. false s'il n'y a rien à y lire.
static bool RelireMessages(nvs_handle_t memoire)
{
    size_t taille = 0;
    if (nvs_get_blob(memoire, "msgs", nullptr, &taille) != ESP_OK || taille == 0 || taille >= kTailleMaxMessages)
    {
        return false;
    }

    std::string texte(taille, '\0');
    if (nvs_get_blob(memoire, "msgs", texte.data(), &taille) != ESP_OK)
    {
        return false;
    }

    std::lock_guard<std::mutex> verrou(verrouMessages);
    messages.Deserialize(texte);
    return true;
}

// Au démarrage : prépare la partition des messages, puis relit ceux qui n'avaient pas été lus.
static void ChargerMessages()
{
    // Même séquence que pour la partition des réglages : pleine ou d'une ancienne version,
    // on l'efface et on recommence.
    esp_err_t partition = nvs_flash_init_partition(kPartitionMessages);
    if (partition == ESP_ERR_NVS_NO_FREE_PAGES || partition == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        nvs_flash_erase_partition(kPartitionMessages);
        partition = nvs_flash_init_partition(kPartitionMessages);
    }
    partitionMessagesPrete = partition == ESP_OK;
    if (!partitionMessagesPrete)
    {
        ESP_LOGW(TAG, "Partition des messages indisponible (%s) : ils seront gardes avec les reglages",
                 esp_err_to_name(partition));
    }

    bool relus = false;
    nvs_handle_t memoire;
    if (OuvrirMemoireMessages(NVS_READONLY, &memoire))
    {
        relus = RelireMessages(memoire);
        nvs_close(memoire);
    }

    // Rien dans la nouvelle partition : les messages laissés par un firmware d'avant.
    if (!relus && partitionMessagesPrete && nvs_open("companion", NVS_READONLY, &memoire) == ESP_OK)
    {
        RelireMessages(memoire);
        nvs_close(memoire);
    }

    printf("MESSAGE|relus|%d en attente\n", messages.Count());
}

// Tâche du SERVEUR WEB : un message arrive. On le nettoie (l'écran ne sait écrire que les
// caractères de sa police), on le range dans la file, puis on prévient la tâche principale
// par une demande, comme le ferait une tuile. Le contenu du message ne va dans aucun log.
companion::web::WebMessageResult SourceWeb::PostMessage(const std::string& text, const std::string& detail,
                                                        const std::string& state, const std::string& drawing,
                                                        int& waiting)
{
    using companion::tools::AddResult;
    using companion::tools::MessageKind;
    using companion::web::WebMessageResult;

    // Un dessin est un mot : il n'est jamais remplacé, et son texte est une légende.
    const bool dessin = !drawing.empty();
    companion::tools::Message message;
    message.text = companion::ui::CompanionScreen::Printable(text);
    message.detail = companion::ui::CompanionScreen::Printable(detail);
    message.kind = dessin ? MessageKind::Note : state == "ok" ? MessageKind::Ok : state == "echec" ? MessageKind::Error :
                   state.empty() ? MessageKind::Note : MessageKind::Info;
    if (message.kind == MessageKind::Note)
    {
        message.detail.clear();   // un mot n'a pas de ligne de précision
    }

    {
        std::lock_guard<std::mutex> verrou(verrouMessages);
        waiting = messages.Count();
    }

    // Le dessin est lu en entier avant d'être gardé : rien n'oblige une requête à venir de
    // notre page, et ce qui entre dans la file doit pouvoir être dessiné.
    if (dessin)
    {
        std::vector<companion::tools::DrawingStroke> traits;
        if (!companion::tools::DecodeDrawing(drawing, traits))
        {
            return WebMessageResult::BadDrawing;
        }
        message.drawing = drawing;
    }
    if (message.text.empty() && !dessin)
    {
        return WebMessageResult::Empty;
    }
    if (NombreCaracteres(message.text) > (dessin ? kLegendeCaracteres : kMessageCaracteres) ||
        NombreCaracteres(message.detail) > kPrecisionCaracteres)
    {
        return WebMessageResult::TooLong;
    }

    // L'heure d'arrivée, si la carte la connaît.
    if (horloge.IsSet() && meteo.UtcOffsetKnown())
    {
        message.time = horloge.FormatTime(meteo.UtcOffsetSeconds());
    }

    AddResult resultat;
    std::string aGarder;
    {
        std::lock_guard<std::mutex> verrou(verrouMessages);
        resultat = messages.Add(message);
        waiting = messages.Count();
        aGarder = messages.Serialize();
    }

    printf("MESSAGE|recu|%s|%s|%d en attente\n", dessin ? "dessin" : message.kind == MessageKind::Note ? "mot" : "annonce",
           resultat == AddResult::Added ? "ajoute" : resultat == AddResult::Replaced ? "remplace" : "refuse, file pleine",
           waiting);
    if (resultat == AddResult::Full)
    {
        return WebMessageResult::Full;
    }

    EnregistrerMessages(aGarder);
    DeposerDemande(kDemandeMessageArrive);
    return resultat == AddResult::Added ? WebMessageResult::Added : WebMessageResult::Replaced;
}

// ---------------------------------------------------------------------------
// La liaison avec Kiwibi
// ---------------------------------------------------------------------------
// Kiwibi est le service qui permet de suivre la carte et de lui écrire de partout. La
// carte y envoie ses mesures et ses réglages, et en reçoit des ordres : afficher un message,
// changer un réglage, redémarrer… C'est facultatif : sans code de connexion, la carte ne
// contacte pas Kiwibi et fait tout le reste.
// Tout passe par le composant « kiwibi », en chiffré ; ici, on relie seulement ses ordres
// à ce que la carte sait déjà faire.
//
// Le code de connexion est collé dans la page web, une seule fois. Il contient une clé :
// il est gardé en mémoire permanente (clé « kiwibi ») et n'est jamais écrit dans un log.
static constexpr int kMesuresKiwibiSecondes = 60;
static kiwibi::Client liaison;                       // à la tâche principale, sauf IsConnected
static std::mutex verrouKiwibi;                      // protège les deux lignes suivantes
static std::optional<std::string> codeKiwibiRecu;    // donné par la page, pas encore appliqué
static bool kiwibiRegle = false;

// Une donnée d'un ordre ; vide si elle n'y est pas.
static std::string ChampKiwibi(const kiwibi::Fields& data, const char* nom)
{
    const auto champ = data.find(nom);
    return champ == data.end() ? std::string() : champ->second;
}

// Les trois écritures de Kiwibi, dans les deux sens : « on » / « off », l'heure « 07:30 »
// (en minutes depuis minuit) et les jours « 135 » (lundi, mercredi, vendredi ; un bit par
// jour dans la carte, bit 0 = lundi).
static std::string EcrireBascule(bool valeur) { return valeur ? "on" : "off"; }

static std::string EcrireHeure(int minutes)
{
    char texte[16];
    snprintf(texte, sizeof(texte), "%02d:%02d", minutes / 60, minutes % 60);
    return texte;
}

static bool LireHeure(const std::string& texte, int& minutes)
{
    int heure = 0;
    int minute = 0;
    if (sscanf(texte.c_str(), "%2d:%2d", &heure, &minute) != 2 || heure < 0 || heure > 23 || minute < 0 || minute > 59)
    {
        return false;
    }
    minutes = heure * 60 + minute;
    return true;
}

static std::string EcrireJours(int jours)
{
    std::string texte;
    for (int i = 0; i < 7; i++)
    {
        if (jours & (1 << i))
        {
            texte += static_cast<char>('1' + i);
        }
    }
    return texte;
}

static int LireJours(const std::string& texte)
{
    int jours = 0;
    for (const char c : texte)
    {
        if (c >= '1' && c <= '7')
        {
            jours |= 1 << (c - '1');
        }
    }
    return jours;
}

// Un réglage fait d'un seul nombre, ou d'une seule bascule : son nom dans Kiwibi, sa place
// dans les réglages de la carte et, pour un nombre, ses limites.
using Reglages = companion::web::WebSettings;
// La carte décrit elle-même ses ordres à Kiwibi : leur nom, ce qu'ils attendent, et la carte
// de la page où ils sont rangés. Kiwibi construit sa page d'après cette description.
static kiwibi::OrderInfo DecrireReglage(const char* nom, kiwibi::Parameter parametre, const char* description)
{
    return {nom, {std::move(parametre)}, "Réglages", "", 0, true, description};
}

struct NombreKiwibi { const char* nom; int Reglages::*place; int min; int max; kiwibi::OrderInfo (*decrire)(); };
struct BasculeKiwibi { const char* nom; bool Reglages::*place; const char* titre; const char* court; const char* description; };
static constexpr NombreKiwibi kNombresKiwibi[] = {
    {"volume", &Reglages::volume, 0, 100,
     [] { return DecrireReglage("Volume", kiwibi::Number("value", 0, 100, "%").Named("Volume"),
                                         "Volume du haut-parleur du compagnon, de 0 (muet) à 100 %."); }},
    {"brightness", &Reglages::brightness, 10, 100,
     [] { return DecrireReglage("Luminosité de l'écran", kiwibi::Number("value", 10, 100, "%").Named("Luminosité"),
                                         "Luminosité de l'écran, de 10 à 100 %."); }},
    {"idle_clock", &Reglages::idleSeconds, 0, 24 * 3600,
     [] {
         return DecrireReglage("Horloge de veille après", kiwibi::Choose("value", {{"60", "1 min"}, {"300", "5 min"}, {"900", "15 min"}, {"0", "Jamais"}})
                                                              .Named("Délai"),
                                 "Délai sans activité avant que l'écran passe à l'horloge de veille.");
     }},
    {"screen_off", &Reglages::offSeconds, 0, 24 * 3600,
     [] {
         return DecrireReglage("Écran éteint après", kiwibi::Choose("value", {{"300", "5 min"}, {"900", "15 min"}, {"3600", "1 h"}, {"0", "Jamais"}})
                                                         .Named("Délai"),
                                 "Délai sans activité avant que l'écran s'éteigne.");
     }},
};
static constexpr BasculeKiwibi kBasculesKiwibi[] = {
    {"auto_standby", &Reglages::autoStandby, "Veille automatique de l'écran", "Veille automatique", "Met l'écran en veille tout seul, d'après les deux délais."},
    {"motion_wake", &Reglages::wakeOnMotion, "Réveil de l'écran au mouvement", "Réveil au mouvement", "Rallume l'écran quand quelqu'un bouge devant le compagnon."},
    {"flip_screen", &Reglages::flipped, "Écran retourné", "Écran retourné", "Retourne l'affichage, pour un compagnon posé dans l'autre sens."},
    {"greetings", &Reglages::greetings, "Bonjour et bonsoir", "Bonjour et bonsoir", "Le compagnon salue le matin et le soir, sauf pendant la plage de nuit."},
    {"quotes", &Reglages::quotes, "Citation sous l'horloge", "Citation", "Affiche une citation sous l'horloge de veille."},
    {"face_mood", &Reglages::faceMood, "Humeur du visage", "Humeur du visage", "Le visage réagit à l'air, à la chaleur, au froid et à l'heure, avec un décor selon la date."},
};

// Change un réglage par le même chemin que la page web : la tâche principale l'appliquera.
// "changer" rend false si la valeur reçue est incorrecte.
template <typename F>
static kiwibi::Result ChangerReglageKiwibi(F changer)
{
    Reglages reglages;
    std::string inutile;
    sourceWeb.Settings(reglages, inutile);
    if (!changer(reglages))
    {
        return kiwibi::Refused("valeur incorrecte");
    }
    sourceWeb.Change(reglages);
    return kiwibi::Done();
}

static void DeclarerReglagesKiwibi()
{
    for (const NombreKiwibi& nombre : kNombresKiwibi)
    {
        liaison.OnOrder(nombre.nom, nombre.decrire(), [&nombre](const kiwibi::Fields& data) {
            return ChangerReglageKiwibi([&](Reglages& reglages) {
                const std::string texte = ChampKiwibi(data, "value");
                char* fin = nullptr;
                const long valeur = strtol(texte.c_str(), &fin, 10);
                if (texte.empty() || *fin != '\0' || valeur < nombre.min || valeur > nombre.max)
                {
                    return false;
                }
                reglages.*nombre.place = static_cast<int>(valeur);
                return true;
            });
        });
    }
    for (const BasculeKiwibi& bascule : kBasculesKiwibi)
    {
        liaison.OnOrder(bascule.nom, DecrireReglage(bascule.titre, kiwibi::Switch("value").Named(bascule.court), bascule.description), [&bascule](const kiwibi::Fields& data) {
            return ChangerReglageKiwibi([&](Reglages& reglages) {
                reglages.*bascule.place = ChampKiwibi(data, "value") == "on";
                return true;
            });
        });
    }
    const kiwibi::OrderInfo nuit{"Plage de nuit",
                                 {kiwibi::Switch("enabled").Named("Active"), kiwibi::Time("from").Named("De"), kiwibi::Time("to").Named("À")},
                                 "Réglages", "", 0, true,
                                 "Pendant cette plage, les messages arrivent sans son et les alertes se taisent."};
    liaison.OnOrder("night", nuit, [](const kiwibi::Fields& data) {
        return ChangerReglageKiwibi([&](Reglages& reglages) {
            reglages.nightEnabled = ChampKiwibi(data, "enabled") == "on";
            return LireHeure(ChampKiwibi(data, "from"), reglages.nightFrom) && LireHeure(ChampKiwibi(data, "to"), reglages.nightTo);
        });
    });
    const kiwibi::OrderInfo reveil{"Réveil",
                                   {kiwibi::Switch("enabled").Named("Actif"), kiwibi::Time("time").Named("Heure").Confidential(),
                                    kiwibi::Days("days").Named("Jours").Optional().Confidential()},
                                   "Réveils", "", 0, true,
                                   "Fait sonner le compagnon à l'heure choisie, certains jours ou une seule fois."};
    liaison.OnOrder("alarm", reveil, [](const kiwibi::Fields& data) {
        return ChangerReglageKiwibi([&](Reglages& reglages) {
            int minutes = 0;
            if (!LireHeure(ChampKiwibi(data, "time"), minutes))
            {
                return false;
            }
            reglages.alarmEnabled = ChampKiwibi(data, "enabled") == "on";
            reglages.alarmHour = minutes / 60;
            reglages.alarmMinute = minutes % 60;
            reglages.alarmDays = LireJours(ChampKiwibi(data, "days"));
            return true;
        });
    });
    for (int i = 0; i < companion::tools::ReminderList::kCount; i++)
    {
        const kiwibi::OrderInfo rappel{"Rappel " + std::to_string(i + 1),
                                       {kiwibi::Switch("enabled").Named("Actif"), kiwibi::Time("time").Named("Heure").Confidential(),
                                        kiwibi::Days("days").Named("Jours").Optional().Confidential(),
                                        kiwibi::Text("text", 60).Named("Texte").Optional().Confidential()},
                                       "Rappels", "", 0, true,
                                       "Affiche ce texte à l'heure choisie, certains jours ou une seule fois, et sonne même la nuit."};
        liaison.OnOrder("reminder_" + std::to_string(i + 1), rappel, [i](const kiwibi::Fields& data) {
            int minutes = 0;
            if (!LireHeure(ChampKiwibi(data, "time"), minutes))
            {
                return kiwibi::Refused("heure incorrecte");
            }
            companion::web::WebReminder rappel;
            rappel.enabled = ChampKiwibi(data, "enabled") == "on";
            rappel.hour = minutes / 60;
            rappel.minute = minutes % 60;
            rappel.days = LireJours(ChampKiwibi(data, "days"));
            rappel.text = ChampKiwibi(data, "text");
            return sourceWeb.SetReminder(i, rappel) ? kiwibi::Done() : kiwibi::Refused("texte trop long");
        });
    }
}

// Les réglages en vigueur, tels que Kiwibi les montre : il voit donc aussi ceux que l'on
// change sur l'écran ou dans la page web. SetState n'envoie rien si rien n'a changé.
static void AnnoncerReglagesKiwibi()
{
    Reglages reglages;
    std::string inutile;
    sourceWeb.Settings(reglages, inutile);

    kiwibi::Fields etat;
    for (const NombreKiwibi& nombre : kNombresKiwibi)
    {
        etat[nombre.nom] = std::to_string(reglages.*nombre.place);
    }
    for (const BasculeKiwibi& bascule : kBasculesKiwibi)
    {
        etat[bascule.nom] = EcrireBascule(reglages.*bascule.place);
    }
    etat["night_enabled"] = EcrireBascule(reglages.nightEnabled);
    etat["night_from"] = EcrireHeure(reglages.nightFrom);
    etat["night_to"] = EcrireHeure(reglages.nightTo);
    etat["alarm_enabled"] = EcrireBascule(reglages.alarmEnabled);
    etat["alarm_time"] = EcrireHeure(reglages.alarmHour * 60 + reglages.alarmMinute);
    etat["alarm_days"] = EcrireJours(reglages.alarmDays);

    std::vector<companion::web::WebReminder> liste;
    sourceWeb.Reminders(liste);
    for (size_t i = 0; i < liste.size(); i++)
    {
        const std::string nom = "reminder_" + std::to_string(i + 1);
        etat[nom + "_enabled"] = EcrireBascule(liste[i].enabled);
        etat[nom + "_time"] = EcrireHeure(liste[i].hour * 60 + liste[i].minute);
        etat[nom + "_days"] = EcrireJours(liste[i].days);
        etat[nom + "_text"] = liste[i].text;
    }
    liaison.SetState(etat);
}

// Ce que la carte remarque : un mouvement après cinq minutes de calme, une fenêtre ouverte,
// un air chargé (une fois par heure au plus, car il peut hésiter entre deux niveaux).
static void SignalerEvenementsKiwibi()
{
    static constexpr int64_t kCalmeUs = 5 * 60 * 1000000LL;
    static constexpr int64_t kEntreDeuxAirsUs = 60 * 60 * 1000000LL;
    static int64_t mouvementVu = -1;
    static int64_t airSignale = -1;
    static bool fenetreVue = false;

    if (dernierMouvementUs >= 0 && dernierMouvementUs != mouvementVu)
    {
        if (mouvementVu < 0 || dernierMouvementUs - mouvementVu >= kCalmeUs)
        {
            liaison.Report("motion");
        }
        mouvementVu = dernierMouvementUs;
    }

    if (fenetre.IsOpen() != fenetreVue)
    {
        fenetreVue = !fenetreVue;
        if (fenetreVue)
        {
            liaison.Report("window_open");
        }
    }

    const int64_t maintenant = esp_timer_get_time();
    if (mesureConnue && !ambiance.IsWarmingUp() && derniereMesure.air == companion::sensors::AirLevel::High &&
        (airSignale < 0 || maintenant - airSignale >= kEntreDeuxAirsUs))
    {
        airSignale = maintenant;
        liaison.Report("air_poor");
    }
}

// Dépose un mot ou un dessin dans la file des messages, et dit ce que la carte en a fait.
static kiwibi::Result DeposerMessageKiwibi(const std::string& texte, const std::string& dessin, const char* tropLong)
{
    int enAttente = 0;
    using companion::web::WebMessageResult;
    switch (sourceWeb.PostMessage(texte, "", "", dessin, enAttente))
    {
    case WebMessageResult::Added:
    case WebMessageResult::Replaced: return kiwibi::Done();
    case WebMessageResult::Full: return kiwibi::Refused("la carte a déjà cinq messages non lus");
    case WebMessageResult::TooLong: return kiwibi::Refused(tropLong);
    default: return kiwibi::Refused("message vide ou illisible");
    }
}

// Un ordre « notify » : le même chemin qu'un mot écrit dans la page web de la carte.
static kiwibi::Result AfficherMessageKiwibi(const kiwibi::Fields& data)
{
    const std::string titre = ChampKiwibi(data, "title");
    const std::string texte = titre.empty() ? ChampKiwibi(data, "text") : titre + " : " + ChampKiwibi(data, "text");

    return DeposerMessageKiwibi(texte, "", "120 caractères au plus, titre compris");
}

// Un ordre « drawing » : des traits, au format de la page web (voir Drawing.h), et une légende.
static kiwibi::Result AfficherDessinKiwibi(const kiwibi::Fields& data)
{
    const std::string dessin = ChampKiwibi(data, "drawing");
    return dessin.empty() ? kiwibi::Refused("dessin vide")
                          : DeposerMessageKiwibi(ChampKiwibi(data, "caption"), dessin, "légende : 60 caractères au plus");
}

// Les textes décrits à Kiwibi, en anglais : il montre à chacun ceux de sa langue (SDK 0.8.0).
// Une clé désigne chaque texte (kiwibi::Key) ; ce qui n'est pas traduit reste en français.
// « reboot », « shutdown » et « unlink » sont traduits par Kiwibi lui-même.
static void DeclarerAnglaisKiwibi()
{
    namespace Key = kiwibi::Key;
    kiwibi::Texts textes;
    // Un texte à la fois : une liste écrite d'un seul bloc ({…}) construit tous ses textes
    // en même temps sur la pile de la tâche, et la fait déborder.
    const auto ajouter = [&textes](std::string key, std::string text) { textes.emplace_back(std::move(key), std::move(text)); };
    ajouter(Key::Name(), "Companion");
    ajouter(Key::Group("Messages"), "Messages");
    ajouter(Key::Group("Réglages"), "Settings");
    ajouter(Key::Group("Réveils"), "Alarms");
    ajouter(Key::Group("Rappels"), "Reminders");
    ajouter(Key::Group("Poser une question"), "Ask a question");
    // Mesures et événements
    ajouter(Key::Signal("temperature"), "Temperature");
    ajouter(Key::About("temperature"), "Temperature of the room where the companion stands.");
    ajouter(Key::Signal("humidity"), "Humidity");
    ajouter(Key::About("humidity"), "Relative humidity of the air in the room.");
    ajouter(Key::Signal("pressure"), "Pressure");
    ajouter(Key::About("pressure"), "Air pressure; a quick drop often means bad weather is coming.");
    ajouter(Key::Signal("gas_resistance"), "Gas sensor resistance");
    ajouter(Key::About("gas_resistance"), "The higher it is, the cleaner the air. Missing while the sensor warms up, at startup.");
    ajouter(Key::Signal("motion"), "Motion");
    ajouter(Key::About("motion"), "Someone moved in front of the companion.");
    ajouter(Key::Signal("window_open"), "Window open");
    ajouter(Key::About("window_open"), "The temperature dropped by at least 1 degree in 15 minutes: a window was probably just opened.");
    ajouter(Key::Signal("air_poor"), "Air needs refreshing");
    ajouter(Key::About("air_poor"), "The air in the room is stale, time to let fresh air in. Reported once an hour at most.");
    ajouter(Key::Signal("battery"), "Battery");
    ajouter(Key::About("battery"), "Charge level of the companion's battery, computed by its power chip.");
    ajouter(Key::Signal("battery_voltage"), "Battery voltage");
    ajouter(Key::About("battery_voltage"), "About 4.2 V when full and 3.3 V when empty.");
    ajouter(Key::Signal("usb_on"), "Plugged into USB");
    ajouter(Key::About("usb_on"), "The companion gets power from its USB port: computer, charger or power bank.");
    ajouter(Key::Signal("usb_off"), "On battery");
    ajouter(Key::About("usb_off"), "No more power from the USB port: the companion runs on its battery.");
    ajouter(Key::Signal("charge_on"), "Charging started");
    ajouter(Key::About("charge_on"), "The companion's battery is starting to charge.");
    ajouter(Key::Signal("charge_done"), "Battery charged");
    ajouter(Key::About("charge_done"), "The companion's battery has finished charging.");
    // Messages
    ajouter(Key::Order("notify"), "Message");
    ajouter(Key::OrderAbout("notify"), "Shows a message on the screen; it waits an hour if the companion is offline.");
    ajouter(Key::Parameter("notify", "title"), "Message title");
    ajouter(Key::Parameter("notify", "text"), "Message to show");
    ajouter(Key::Order("drawing"), "Drawing");
    ajouter(Key::OrderAbout("drawing"), "Shows a drawing on the screen, with its caption if one is given.");
    ajouter(Key::Parameter("drawing", "drawing"), "Drawing");
    ajouter(Key::Parameter("drawing", "caption"), "Caption");
    // Question
    ajouter(Key::Order("ask"), "Ask a question");
    ajouter(Key::OrderAbout("ask"), "The companion answers on its screen, from its sensors or the weather.");
    ajouter(Key::Parameter("ask", "question"), "Question");
    ajouter(Key::Choice("ask", "question", "air_etat"), "The air in the room");
    ajouter(Key::Choice("ask", "question", "air_conseil"), "Advice about the air");
    ajouter(Key::Choice("ask", "question", "aerer"), "Should I air the room?");
    ajouter(Key::Choice("ask", "question", "meteo"), "The weather");
    ajouter(Key::Choice("ask", "question", "sortie"), "What should I wear?");
    ajouter(Key::Choice("ask", "question", "prevision"), "The forecast");
    ajouter(Key::Choice("ask", "question", "parapluie"), "An umbrella?");
    ajouter(Key::Choice("ask", "question", "barometre"), "The barometer");
    // Réglages : nombres
    ajouter(Key::Order("volume"), "Volume");
    ajouter(Key::OrderAbout("volume"), "Volume of the companion's speaker, from 0 (muted) to 100%.");
    ajouter(Key::Parameter("volume", "value"), "Volume");
    ajouter(Key::Order("brightness"), "Screen brightness");
    ajouter(Key::OrderAbout("brightness"), "Screen brightness, from 10 to 100%.");
    ajouter(Key::Parameter("brightness", "value"), "Brightness");
    ajouter(Key::Order("idle_clock"), "Standby clock after");
    ajouter(Key::OrderAbout("idle_clock"), "Time without activity before the screen switches to the standby clock.");
    ajouter(Key::Parameter("idle_clock", "value"), "Delay");
    ajouter(Key::Choice("idle_clock", "value", "0"), "Never");
    ajouter(Key::Order("screen_off"), "Screen off after");
    ajouter(Key::OrderAbout("screen_off"), "Time without activity before the screen turns off.");
    ajouter(Key::Parameter("screen_off", "value"), "Delay");
    ajouter(Key::Choice("screen_off", "value", "0"), "Never");
    // Réglages : bascules
    ajouter(Key::Order("auto_standby"), "Automatic screen standby");
    ajouter(Key::OrderAbout("auto_standby"), "Puts the screen on standby by itself, based on the two delays.");
    ajouter(Key::Parameter("auto_standby", "value"), "Automatic standby");
    ajouter(Key::Order("motion_wake"), "Wake the screen on motion");
    ajouter(Key::OrderAbout("motion_wake"), "Turns the screen back on when someone moves in front of the companion.");
    ajouter(Key::Parameter("motion_wake", "value"), "Wake on motion");
    ajouter(Key::Order("flip_screen"), "Flipped screen");
    ajouter(Key::OrderAbout("flip_screen"), "Turns the display upside down, for a companion placed the other way round.");
    ajouter(Key::Parameter("flip_screen", "value"), "Flipped screen");
    ajouter(Key::Order("greetings"), "Good morning and good evening");
    ajouter(Key::OrderAbout("greetings"), "The companion says hello in the morning and evening, except during night hours.");
    ajouter(Key::Parameter("greetings", "value"), "Good morning and good evening");
    ajouter(Key::Order("quotes"), "Quote under the clock");
    ajouter(Key::OrderAbout("quotes"), "Shows a quote under the standby clock.");
    ajouter(Key::Parameter("quotes", "value"), "Quote");
    ajouter(Key::Order("face_mood"), "Face mood");
    ajouter(Key::OrderAbout("face_mood"), "The face reacts to the air, heat, cold and time of day, with a setting that depends on the date.");
    ajouter(Key::Parameter("face_mood", "value"), "Face mood");
    // Nuit et réveil
    ajouter(Key::Order("night"), "Night hours");
    ajouter(Key::OrderAbout("night"), "During these hours, messages arrive without sound and alerts stay quiet.");
    ajouter(Key::Parameter("night", "enabled"), "On");
    ajouter(Key::Parameter("night", "from"), "From");
    ajouter(Key::Parameter("night", "to"), "To");
    ajouter(Key::Order("alarm"), "Alarm");
    ajouter(Key::OrderAbout("alarm"), "Makes the companion ring at the chosen time, on some days or just once.");
    ajouter(Key::Parameter("alarm", "enabled"), "On");
    ajouter(Key::Parameter("alarm", "time"), "Time");
    ajouter(Key::Parameter("alarm", "days"), "Days");
    for (int i = 0; i < companion::tools::ReminderList::kCount; i++)
    {
        const std::string rappel = "reminder_" + std::to_string(i + 1);
        ajouter(Key::Order(rappel), "Reminder " + std::to_string(i + 1));
        ajouter(Key::OrderAbout(rappel), "Shows this text at the chosen time, on some days or just once, and rings even at night.");
        ajouter(Key::Parameter(rappel, "enabled"), "On");
        ajouter(Key::Parameter(rappel, "time"), "Time");
        ajouter(Key::Parameter(rappel, "days"), "Days");
        ajouter(Key::Parameter(rappel, "text"), "Text");
    }
    liaison.Translate("en", std::move(textes));
}

static void DemarrerKiwibi()
{
    static bool ordresDeclares = false;
    if (!ordresDeclares)
    {
        ordresDeclares = true;
        liaison.Describe("companion", "Compagnon");
        // Son rôle principal, pour son icône dans Kiwibi : un écran (messages, dessins, rappels).
        liaison.SetCategory(kiwibi::Category::Display);
        // Des mesures et événements du vocabulaire commun : leur nom et leur unité restent ceux de Kiwibi,
        // la carte n'ajoute que leur description et ce qui ne doit aller à aucun service d'IA.
        liaison.DescribeMeasure({"temperature", "Température", "°C", 1, "Température de la pièce où se trouve le compagnon."});
        liaison.DescribeMeasure({"humidity", "Humidité", "%", 0, "Humidité relative de l'air de la pièce."});
        liaison.DescribeMeasure({"pressure", "Pression", "hPa", 0, "Pression de l'air ; une baisse rapide annonce souvent du mauvais temps."});
        liaison.DescribeMeasure({"gas_resistance", "Résistance du capteur de gaz", "Ω", 0,
                                 "Plus elle est haute, plus l'air est propre. Absente pendant que le capteur chauffe, au démarrage."});
        liaison.DescribeEvent({"motion", "Mouvement", false, "Quelqu'un a bougé devant le compagnon.", true});
        liaison.DescribeEvent({"window_open", "Fenêtre ouverte", false,
                               "La température a perdu au moins 1 degré en 15 minutes : une fenêtre vient sans doute d'être ouverte."});
        liaison.DescribeEvent({"air_poor", "Air à renouveler", true, "L'air de la pièce est chargé, il est temps d'aérer. Signalé une fois par heure au plus."});
        // L'alimentation. « battery » et « battery_voltage » sont au vocabulaire commun ; les
        // événements sont propres à la carte. Envoyés seulement si une batterie est branchée.
        liaison.DescribeMeasure({"battery", "Batterie", "%", 0, "Niveau de la batterie du compagnon, calculé par sa puce d'énergie."});
        liaison.DescribeMeasure({"battery_voltage", "Tension de la batterie", "V", 2, "Environ 4,2 V pleine et 3,3 V vide."});
        liaison.DescribeEvent({"usb_on", "Branché sur l'USB", false,
                               "Le compagnon reçoit du courant par sa prise USB : ordinateur, chargeur ou batterie externe."});
        liaison.DescribeEvent({"usb_off", "Sur batterie", false, "Plus de courant par la prise USB : le compagnon vit sur sa batterie."});
        liaison.DescribeEvent({"charge_on", "Charge commencée", false, "La batterie du compagnon commence à se charger."});
        liaison.DescribeEvent({"charge_done", "Batterie chargée", false, "La charge de la batterie du compagnon est terminée."});
        // Un message ou un dessin attend la carte une heure, au lieu de trente secondes.
        liaison.OnOrder("notify",
                        {"Message",
                         {kiwibi::Text("title", 60).Named("Titre du message").Optional().Confidential(),
                          kiwibi::Text("text", 500).Named("Message à afficher").Confidential()},
                         "Messages", "", 3600, true,
                         "Affiche un message sur l'écran ; il attend une heure si le compagnon est hors ligne."},
                        AfficherMessageKiwibi);
        liaison.OnOrder("drawing",
                        {"Dessin", {kiwibi::Of("drawing", "drawing").Named("Dessin"), kiwibi::Text("caption", 60).Named("Légende").Optional().Confidential()},
                         "Messages", "", 3600, true, "Affiche un dessin sur l'écran, avec sa légende si elle est donnée."},
                        AfficherDessinKiwibi);
        // « reboot », « shutdown » et « unlink » : ceux du vocabulaire commun de Kiwibi, sans description.
        liaison.OnOrder("reboot", [](const kiwibi::Fields&) {
            sourceWeb.Board(companion::web::WebBoardAction::Restart);   // dans la seconde, après la réponse
            return kiwibi::Done();
        });
        liaison.OnOrder("shutdown", [](const kiwibi::Fields&) {
            sourceWeb.Board(companion::web::WebBoardAction::Shutdown);
            return kiwibi::Done();
        });
        // Envoyé par Kiwibi quand on y délie la carte : elle oublie son code de connexion, comme
        // si on l'avait effacé dans la page web. La liaison est coupée par la boucle, juste
        // après cette réponse ; tout le reste continue de marcher.
        liaison.OnOrder("unlink", [](const kiwibi::Fields&) {
            sourceWeb.ConnectKiwibi("");
            return kiwibi::Done();
        });
        // La réponse s'affiche sur l'écran de la carte.
        const kiwibi::OrderInfo question{
            "Poser une question",
            {kiwibi::Choose("question", {{"air_etat", "L'air de la pièce"}, {"air_conseil", "Un conseil pour l'air"}, {"aerer", "Faut-il aérer ?"},
                                         {"meteo", "La météo"}, {"sortie", "Comment s'habiller ?"}, {"prevision", "Les prévisions"},
                                         {"parapluie", "Un parapluie ?"}, {"barometre", "Le baromètre"}})
                 .Named("Question")},
            "Poser une question", "", 0, false,
            "Le compagnon répond sur son écran, d'après ses capteurs ou la météo."};
        liaison.OnOrder("ask", question, [](const kiwibi::Fields& data) {
            return sourceWeb.Ask(ChampKiwibi(data, "question")) ? kiwibi::Done() : kiwibi::Refused("la carte est occupée");
        });
        DeclarerReglagesKiwibi();
        DeclarerAnglaisKiwibi();

        // Le code gardé en mémoire permanente, relu une seule fois.
        nvs_handle_t memoire;
        if (nvs_open("companion", NVS_READONLY, &memoire) == ESP_OK)
        {
            size_t taille = 0;
            if (nvs_get_str(memoire, "kiwibi", nullptr, &taille) == ESP_OK && taille > 1)
            {
                std::string code(taille, '\0');
                nvs_get_str(memoire, "kiwibi", code.data(), &taille);
                code.resize(taille - 1);   // sans le zéro final
                const bool lance = liaison.Start(code, esp_app_get_description()->version);
                std::lock_guard<std::mutex> verrou(verrouKiwibi);
                kiwibiRegle = lance;
            }
            nvs_close(memoire);
        }
    }
}

// Une fois par seconde : annonce ce qui a changé, et applique le code que la page web vient
// de donner.
static void SuivreKiwibi()
{
    bool regle = false;
    {
        std::lock_guard<std::mutex> verrou(verrouKiwibi);
        regle = kiwibiRegle;
    }
    if (regle)
    {
        AnnoncerReglagesKiwibi();
        SignalerEvenementsKiwibi();
    }

    std::string code;
    {
        std::lock_guard<std::mutex> verrou(verrouKiwibi);
        if (!codeKiwibiRecu || !reseau.IsConnected())
        {
            return;
        }
        code = std::move(*codeKiwibiRecu);
        codeKiwibiRecu.reset();
    }

    nvs_handle_t memoire;
    if (nvs_open("companion", NVS_READWRITE, &memoire) == ESP_OK)
    {
        if (code.empty())
        {
            nvs_erase_key(memoire, "kiwibi");
        }
        else if (nvs_set_str(memoire, "kiwibi", code.c_str()) != ESP_OK)
        {
            printf("KIWIBI|code non garde : il faudra le redonner apres un redemarrage\n");
        }
        nvs_commit(memoire);
        nvs_close(memoire);
    }

    if (code.empty())
    {
        liaison.Stop();
    }
    else
    {
        liaison.Start(code, esp_app_get_description()->version);
    }
    printf("KIWIBI|%s\n", code.empty() ? "oublie" : "code applique");
}

// ---------------------------------------------------------------------------
// L'alimentation : câble USB et batterie
// ---------------------------------------------------------------------------
// La puce d'énergie de la carte est lue toutes les cinq secondes. Son état va dans les
// Réglages (ligne « Batterie ») et, si la carte est liée, à Kiwibi : le niveau toutes les
// cinq minutes, et ce qui change (câble, charge) aussitôt. Sans batterie sur la prise BAT,
// Kiwibi ne reçoit rien : il n'y a rien à dire.
//
// Dans le journal (log) : ENERGIE|usb|batterie|charge|niveau|tension, à chaque changement.
static companion::sensors::Axp2101 puceEnergie;

static void DemarrerEnergie(i2c_master_bus_handle_t bus)
{
    int courant = 0;
    int tension = 0;
    if (!puceEnergie.Init(bus) || !puceEnergie.ReadChargeSettings(courant, tension))
    {
        printf("ENERGIE|puce absente\n");
        return;
    }
    printf("ENERGIE|puce prete|charge reglee a %d mA, %d mV\n", courant, tension);
}

static void SuivreEnergie()
{
    static constexpr int64_t kLectureUs = 5 * 1000000LL;
    static constexpr int64_t kEnvoiUs = 5 * 60 * 1000000LL;
    static int64_t derniereLecture = -kLectureUs;
    static int64_t dernierEnvoi = -kEnvoiUs;
    static std::string dernierTexte;
    static bool dernierUsb = false;
    static companion::sensors::PowerWatch guetteur;

    const int64_t maintenant = esp_timer_get_time();
    if (!puceEnergie.IsReady() || maintenant - derniereLecture < kLectureUs)
    {
        return;
    }
    derniereLecture = maintenant;

    companion::sensors::PowerStatus etat;
    if (!puceEnergie.Read(etat))
    {
        return;   // lecture manquée : la suivante est dans cinq secondes
    }

    const std::string texte = companion::sensors::PowerText(etat);
    ecran.SetPowerText(texte);
    if (texte != dernierTexte || etat.usb != dernierUsb)
    {
        dernierTexte = texte;
        dernierUsb = etat.usb;
        printf("ENERGIE|usb %d|batterie %d|charge %d|niveau %d|%d mV\n", etat.usb ? 1 : 0, etat.battery ? 1 : 0,
               etat.charging ? 1 : 0, etat.percent, etat.millivolts);
    }

    {
        std::lock_guard<std::mutex> verrou(verrouKiwibi);
        if (!kiwibiRegle)
        {
            return;
        }
    }

    using companion::sensors::PowerEvent;
    for (const PowerEvent evenement : guetteur.Update(etat))
    {
        switch (evenement)
        {
            case PowerEvent::UsbOn:      liaison.Report("usb_on"); break;
            case PowerEvent::UsbOff:     liaison.Report("usb_off"); break;
            case PowerEvent::ChargeOn:   liaison.Report("charge_on"); break;
            case PowerEvent::ChargeDone: liaison.Report("charge_done"); break;
        }
    }

    if (etat.battery && maintenant - dernierEnvoi >= kEnvoiUs)
    {
        dernierEnvoi = maintenant;
        liaison.Measure({{"battery", etat.percent}, {"battery_voltage", etat.millivolts / 1000.0}});
    }
}

// Appelée à chaque mesure du capteur, toutes les dix secondes : une sur six est envoyée.
static void EnvoyerMesures(const companion::sensors::Environment& mesure)
{
    static int64_t dernierEnvoi = 0;
    const int64_t maintenant = esp_timer_get_time();
    {
        std::lock_guard<std::mutex> verrou(verrouKiwibi);
        if (!kiwibiRegle || (dernierEnvoi != 0 && (maintenant - dernierEnvoi) / 1000000 < kMesuresKiwibiSecondes))
        {
            return;
        }
    }
    dernierEnvoi = maintenant;

    kiwibi::Values valeurs = {{"temperature", mesure.temperatureTenths / 10.0}, {"humidity", mesure.humidity}};
    if (mesure.pressureHpa > 0.0f)
    {
        valeurs["pressure"] = std::round(mesure.pressureHpa * 10.0) / 10.0;
    }
    if (!ambiance.IsWarmingUp())   // avant, la valeur est trop basse
    {
        valeurs["gas_resistance"] = std::round(mesure.gasOhms);
    }
    liaison.Measure(valeurs);
}

void SourceWeb::Kiwibi(bool& configured, bool& connected, std::string& lastError, unsigned& errorCount)
{
    std::lock_guard<std::mutex> verrou(verrouKiwibi);
    configured = kiwibiRegle;
    connected = liaison.IsConnected();
    if (const auto derniere = kiwibi::LastConnectionError(); derniere && !connected)
    {
        lastError = kiwibi::CodeOf(derniere->error);
        errorCount = derniere->count;
    }
}

bool SourceWeb::ConnectKiwibi(const std::string& code)
{
    if (!code.empty() && !kiwibi::ReadConnection(code))
    {
        return false;
    }
    std::lock_guard<std::mutex> verrou(verrouKiwibi);
    codeKiwibiRecu = code;
    kiwibiRegle = !code.empty();
    return true;
}

// ---------------------------------------------------------------------------
// Les rappels à heure fixe
// ---------------------------------------------------------------------------
// Trois rappels, réglés depuis la page web (heure, jours, texte court). À l'heure dite, le
// texte entre dans la file des messages comme un mot : il s'affiche dans la bulle, avec le
// son d'arrivée, et reste jusqu'à ce qu'on touche « Vu ». Un rappel sonne même pendant la
// plage de nuit : son heure a été choisie exprès.
//
// La liste est lue par la tâche principale (chaque seconde) et écrite par la tâche du
// serveur web : d'où le verrou. Elle est gardée en mémoire permanente (clé « reminders »).
// Sans heure connue (pas de Wi-Fi), aucun rappel ne sonne.
static std::mutex verrouRappels;
static companion::tools::ReminderList rappels;
static constexpr size_t kRappelCaracteres = 60;   // longueur maximale du texte d'un rappel
static bool sonRappelDu = false;                  // le prochain message affiché est un rappel

static void ChargerRappels()
{
    nvs_handle_t memoire;
    if (nvs_open("companion", NVS_READONLY, &memoire) != ESP_OK)
    {
        return;   // rien n'a encore été enregistré
    }

    // Premier appel avec nullptr : NVS rend la taille du texte ; second appel : le texte.
    size_t taille = 0;
    if (nvs_get_str(memoire, "reminders", nullptr, &taille) == ESP_OK && taille > 1)
    {
        std::string texte(taille, '\0');
        if (nvs_get_str(memoire, "reminders", texte.data(), &taille) == ESP_OK)
        {
            texte.resize(taille - 1);   // sans le zéro final que NVS compte
            std::lock_guard<std::mutex> verrou(verrouRappels);
            rappels.Deserialize(texte);
        }
    }
    nvs_close(memoire);

    int actifs = 0;
    for (int i = 0; i < companion::tools::ReminderList::kCount; i++)
    {
        actifs += rappels.At(i).enabled ? 1 : 0;
    }
    printf("RAPPEL|charges|%d en service\n", actifs);
}

// Tâche du SERVEUR WEB : la page lit la liste.
void SourceWeb::Reminders(std::vector<companion::web::WebReminder>& reminders)
{
    std::lock_guard<std::mutex> verrou(verrouRappels);
    reminders.clear();
    for (int i = 0; i < companion::tools::ReminderList::kCount; i++)
    {
        const companion::tools::Reminder& rappel = rappels.At(i);
        companion::web::WebReminder copie;
        copie.enabled = rappel.enabled;
        copie.hour = rappel.hour;
        copie.minute = rappel.minute;
        copie.days = rappel.days;
        copie.text = rappel.text;
        reminders.push_back(copie);
    }
}

// Tâche du SERVEUR WEB : la page remplace un rappel. Le texte est nettoyé des caractères
// que l'écran ne sait pas dessiner, puis la liste est enregistrée.
bool SourceWeb::SetReminder(int index, const companion::web::WebReminder& reminder)
{
    companion::tools::Reminder rappel;
    rappel.enabled = reminder.enabled;
    rappel.hour = reminder.hour;
    rappel.minute = reminder.minute;
    rappel.days = static_cast<uint8_t>(reminder.days);
    rappel.text = companion::ui::CompanionScreen::Printable(reminder.text);
    if (NombreCaracteres(rappel.text) > kRappelCaracteres)
    {
        return false;
    }

    std::string aGarder;
    {
        std::lock_guard<std::mutex> verrou(verrouRappels);
        if (!rappels.Set(index, rappel))
        {
            return false;
        }
        aGarder = rappels.Serialize();
    }

    nvs_handle_t memoire;
    if (nvs_open("companion", NVS_READWRITE, &memoire) == ESP_OK)
    {
        nvs_set_str(memoire, "reminders", aGarder.c_str());
        nvs_commit(memoire);
        nvs_close(memoire);
    }
    printf("RAPPEL|regle|numero %d|%s|%02d:%02d|jours %d\n", index + 1, rappel.enabled ? "en service" : "coupe",
           rappel.hour, rappel.minute, rappel.days);
    return true;
}

// Tâche principale, chaque seconde : les rappels dus entrent dans la file des messages.
static void SuivreRappels()
{
    int64_t locale = 0;
    if (!HeureLocale(locale))
    {
        return;
    }

    // Les textes des rappels dus sont copiés sous le verrou, puis traités sans lui.
    std::vector<std::string> dus;
    {
        std::lock_guard<std::mutex> verrou(verrouRappels);
        const int masque = rappels.Update(locale);
        for (int i = 0; i < companion::tools::ReminderList::kCount; i++)
        {
            if (masque & (1 << i))
            {
                dus.push_back(rappels.At(i).text);
                printf("RAPPEL|sonne|numero %d\n", i + 1);
            }
        }
    }

    for (const std::string& texte : dus)
    {
        companion::tools::Message message;
        message.kind = companion::tools::MessageKind::Note;
        message.text = "Rappel : " + texte;
        message.time = horloge.FormatTime(meteo.UtcOffsetSeconds());

        companion::tools::AddResult resultat;
        std::string aGarder;
        {
            std::lock_guard<std::mutex> verrou(verrouMessages);
            resultat = messages.Add(message);
            aGarder = messages.Serialize();
        }

        if (resultat == companion::tools::AddResult::Full)
        {
            printf("RAPPEL|perdu|la file des messages est pleine\n");
            continue;
        }

        EnregistrerMessages(aGarder);
        sonRappelDu = true;
        DeposerDemande(kDemandeMessageArrive);
    }
}

// Tâche principale, chaque seconde : la page web a-t-elle demandé un redémarrage ou un
// arrêt ? La carte l'annonce à l'écran, attend un instant (la réponse à la page doit
// avoir le temps de partir), puis s'exécute. Cette fonction ne rend alors jamais la main.
static void SuivreAlimentation()
{
    const int demande = alimentationDemandee.exchange(0);
    if (demande == 0)
    {
        return;
    }

    const bool arret = demande == 2;
    printf("CARTE|%s|demande par la page web ou par Kiwibi\n", arret ? "arret" : "redemarrage");
    sons.Stop();
    ecran.ShowPhrase(arret ? "Je m'\xC3\xA9teins. \xC3\x80 bient\xC3\xB4t !" : "Je red\xC3\xA9marre...");
    vTaskDelay(pdMS_TO_TICKS(1500));
    liaison.Stop();   // Kiwibi la voit hors ligne tout de suite, au lieu de constater son silence

    if (!arret)
    {
        esp_restart();
    }

    // L'arrêt est un « sommeil profond » sans aucune cause de réveil : le processeur est
    // coupé, il ne consomme presque plus rien, et rien ne le réveillera. La carte ne
    // repart que si on lui coupe puis lui rend le courant, ou par son bouton RST.
    // Avant de dormir : l'écran est éteint, et la broche de son rétroéclairage est figée
    // dans cet état (sans cela elle serait relâchée pendant le sommeil, et l'écran
    // pourrait se rallumer) ; la radio Wi-Fi est coupée.
    //
    // Le rétroéclairage est commandé par des impulsions très rapides (5 000 par seconde) :
    // la luminosité est la part du temps où la broche est à l'état haut. Demander 0 % ne
    // prend effet qu'à l'impulsion suivante ; figer la broche tout de suite pouvait donc
    // la saisir encore à l'état haut, et laisser l'écran éclairé pendant tout l'arrêt.
    // On attend donc que le 0 % soit en place, puis on retire la broche au générateur
    // d'impulsions pour la tenir nous-mêmes à l'état bas, et alors seulement on la fige.
    bsp_display_brightness_set(0);
    vTaskDelay(pdMS_TO_TICKS(50));
    gpio_set_direction(BSP_LCD_BACKLIGHT, GPIO_MODE_INPUT_OUTPUT);   // en sortie, et relisible
    gpio_set_level(BSP_LCD_BACKLIGHT, 0);
    esp_rom_gpio_connect_out_signal(BSP_LCD_BACKLIGHT, SIG_GPIO_OUT_IDX, false, false);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_hold_en(BSP_LCD_BACKLIGHT);
    // L'état réel de la broche, relu une fois figée : 0 = écran éteint.
    printf("CARTE|retroeclairage fige|niveau %d\n", gpio_get_level(BSP_LCD_BACKLIGHT));
    esp_wifi_stop();
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    esp_deep_sleep_start();
}

// Tâche LVGL : on a touché « Vu ». Comme pour une tuile, on dépose une demande.
static bool SurMessageVu(int /*numero*/)
{
    return DeposerDemande(kDemandeMessageVu);
}

// Met l'écran d'accord avec la file : montre le message de tête, ou referme le panneau
// s'il n'en reste aucun. Pendant que le réveil sonne, rien ne doit recouvrir ses boutons :
// le message attendra la fin de la sonnerie (SuivreMessages y revient chaque seconde).
static void AfficherMessage()
{
    companion::tools::Message tete;
    int nombre = 0;
    {
        std::lock_guard<std::mutex> verrou(verrouMessages);
        nombre = messages.Count();
        versionMessageAffiche = messages.Version();
        if (nombre > 0)
        {
            tete = messages.Front();
        }
    }

    if (nombre == 0)
    {
        if (messageAffiche)
        {
            messageAffiche = false;
            ecran.HideMessage();
        }
        return;
    }

    if (alarme.Ringing())
    {
        versionMessageAffiche--;   // pas montré : on y reviendra
        return;
    }

    using Pastille = companion::ui::CompanionScreen::MessageView::Badge;
    using companion::tools::MessageKind;
    companion::ui::CompanionScreen::MessageView vue;
    const bool mot = tete.kind == MessageKind::Note;

    // Un mot dessiné : ses traits sont recopiés pour l'écran, qui les rejouera un à un.
    if (!tete.drawing.empty())
    {
        std::vector<companion::tools::DrawingStroke> traits;
        if (companion::tools::DecodeDrawing(tete.drawing, traits))
        {
            for (const companion::tools::DrawingStroke& trait : traits)
            {
                auto& copie = vue.strokes.emplace_back();
                copie.color = trait.color;
                for (const companion::tools::DrawingPoint& point : trait.points)
                {
                    copie.points.push_back({point.x, point.y});
                }
            }
        }
    }
    const bool dessin = !vue.strokes.empty();
    vue.header = dessin ? "Dessin" : mot ? "Message" : "Annonce";
    if (nombre > 1)
    {
        vue.header += " 1 / " + std::to_string(nombre);
    }
    vue.time = tete.time;
    vue.text = tete.text;
    if (!tete.drawing.empty() && !dessin && vue.text.empty())
    {
        vue.text = "Dessin illisible";   // ne devrait pas arriver : il a été contrôlé à l'arrivée
    }
    vue.detail = tete.detail;
    vue.badge = mot ? Pastille::None : tete.kind == MessageKind::Ok ? Pastille::Ok :
                tete.kind == MessageKind::Error ? Pastille::Error : Pastille::Info;
    ecran.ShowMessage(vue, SurMessageVu, kDemandeMessageVu);
    messageAffiche = true;
}

// On a touché « Vu » : le message de tête est effacé, le suivant apparaît.
static void MessageVu()
{
    std::string aGarder;
    int reste = 0;
    {
        std::lock_guard<std::mutex> verrou(verrouMessages);
        messages.Dismiss();
        reste = messages.Count();
        aGarder = messages.Serialize();
    }

    EnregistrerMessages(aGarder);
    printf("MESSAGE|vu|%d en attente\n", reste);
    AfficherMessage();
}

// Appelée une fois par seconde : rattrape ce que les demandes n'ont pas pu montrer (un
// message relu au démarrage, arrivé pendant une sonnerie ou pendant la visée du code Wi-Fi).
static void SuivreMessages()
{
    uint32_t version = 0;
    int nombre = 0;
    {
        std::lock_guard<std::mutex> verrou(verrouMessages);
        version = messages.Version();
        nombre = messages.Count();
    }

    if (version != versionMessageAffiche || (nombre > 0 && !messageAffiche))
    {
        AfficherMessage();
    }
}

// ---------------------------------------------------------------------------
// Les citations de l'horloge de veille
// ---------------------------------------------------------------------------

// Délai avant un nouvel essai quand le service de citations n'a pas répondu.
static constexpr int64_t kReessayerCitationsUs = 30 * 60 * 1000000LL;

// Appelée une fois par seconde. Une fois par jour, dès que la carte a le Wi-Fi et l'heure,
// elle renouvelle sa réserve de citations ; l'écran dit lesquelles tiennent sous l'horloge.
// Sans Wi-Fi, ou si le service ne répond pas, la réserve précédente continue de servir.
// L'appel bloque une à deux secondes, comme une demande de météo.
// ---------------------------------------------------------------------------
// L'humeur et le décor du visage. Appelée chaque seconde : elle regarde la dernière mesure
// du capteur, l'heure, la date et la météo, et ne prévient l'écran que si quelque chose
// change. L'écran, lui, ne montre l'humeur que sur un visage au repos.
//
// L'humeur, par ordre de priorité :
//   - air chargé                       → il a l'air gêné par moments ;
//   - 27 degrés ou plus dans la pièce  → une goutte de sueur ;
//   - 17 degrés ou moins               → il frissonne ;
//   - de 22 h à 5 h                    → il bâille.
// (27 et 17 sont les seuils « chaud » et « froid » des conseils sur l'air.)
//
// Le décor :
//   - le 1er janvier                                  → des confettis ;
//   - en décembre                                     → un bonnet ;
//   - grand soleil, de jour, 25 degrés ou plus dehors → des lunettes de soleil.
// ---------------------------------------------------------------------------
static void SuivreHumeur()
{
    using companion::ui::FaceDecor;
    using companion::ui::Mood;

    Mood humeur = Mood::None;
    FaceDecor decor = FaceDecor::None;

    if (humeurVisage)
    {
        // L'heure et la date locales, si la carte les connaît.
        int heure = -1;
        int mois = 0;
        int jour = 0;
        int64_t secondes = 0;
        if (HeureLocale(secondes))
        {
            // gmtime_r découpe des secondes en date et heure sans appliquer de fuseau : le
            // décalage du lieu est déjà dans « secondes ».
            const time_t instant = static_cast<time_t>(secondes);
            struct tm date = {};
            gmtime_r(&instant, &date);
            heure = date.tm_hour;
            mois = date.tm_mon + 1;
            jour = date.tm_mday;
        }

        if (mesureConnue && derniereMesure.air == companion::sensors::AirLevel::High)
        {
            humeur = Mood::Stuffy;
        }
        else if (mesureConnue && derniereMesure.temperature >= 27)
        {
            humeur = Mood::Hot;
        }
        else if (mesureConnue && derniereMesure.temperature <= 17)
        {
            humeur = Mood::Cold;
        }
        else if (heure >= 22 || (heure >= 0 && heure < 5))
        {
            humeur = Mood::Tired;
        }

        companion::wifi::Weather temps;
        if (mois == 1 && jour == 1)
        {
            decor = FaceDecor::Confetti;
        }
        else if (mois == 12)
        {
            decor = FaceDecor::WinterHat;
        }
        else if (meteo.Last(temps) && temps.kind == "soleil" && temps.isDay && temps.temperature >= 25)
        {
            decor = FaceDecor::Sunglasses;
        }
    }

    if (humeur == humeurMontree && decor == decorMontre)
    {
        return;
    }

    humeurMontree = humeur;
    decorMontre = decor;
    ecran.SetMood(humeur);
    ecran.SetFaceDecor(decor);

    static const char* const kHumeurs[] = {"aucune", "chaud", "froid", "fatigue", "air charge"};
    static const char* const kDecors[] = {"aucun", "bonnet", "lunettes", "confettis"};
    printf("HUMEUR|%s|decor %s\n", kHumeurs[static_cast<int>(humeur)], kDecors[static_cast<int>(decor)]);
}

static void SuivreCitations()
{
    static bool dejaEssaye = false;
    static int64_t dernierEssaiUs = 0;

    int64_t locale = 0;
    if (!reglages.quotes || !reseau.IsConnected() || !HeureLocale(locale))
    {
        return;
    }

    const int32_t jour = static_cast<int32_t>(locale / 86400);   // le numéro du jour, heure locale
    if (citations.Day() == jour)
    {
        return;   // la réserve est celle d'aujourd'hui
    }

    const int64_t maintenant = esp_timer_get_time();
    if (dejaEssaye && maintenant - dernierEssaiUs < kReessayerCitationsUs)
    {
        return;
    }

    dejaEssaye = true;
    dernierEssaiUs = maintenant;
    const bool recues = citations.Refresh(jour, [](const std::string& citation) { return ecran.QuoteFits(citation); });
    printf("CITATIONS|%s|jour %d|%d en reserve|%d ms\n", recues ? "renouvelees" : "echec", static_cast<int>(jour),
           citations.Count(), static_cast<int>((esp_timer_get_time() - maintenant) / 1000));
}

// Appelée une fois par seconde. Si quelqu'un vient d'arriver à une heure de salut, et que
// la carte ne l'a pas encore salué ce matin (ou ce soir), elle dit bonjour (ou bonsoir),
// puis se pose elle-même une demande, comme si l'on avait touché une tuile.
static void Saluer(LlmEngine& moteur, AgentRuntime& agent)
{
    if (!arriveeVue)
    {
        return;
    }

    // L'arrivée est consommée quoi qu'il arrive : si ce n'est pas l'heure, ou si la carte
    // est occupée, on ne saluera qu'à la prochaine arrivée.
    arriveeVue = false;
    int64_t locale = 0;
    if (!reglages.greetings || !HeureLocale(locale) || !reseau.IsConnected() || EstLaNuit())
    {
        return;
    }

    // L'heure locale est en secondes depuis 1970 : le reste de la division par un jour
    // donne l'heure dans la journée, le quotient le numéro du jour.
    const int heure = static_cast<int>(locale % 86400) / 3600;
    const int32_t jour = static_cast<int32_t>(locale / 86400);
    bool matin = heure >= kBonjourDe && heure < kBonjourA;
    bool soir = heure >= kBonsoirDe && heure < kBonsoirA;
    if (kEssaiSalutations)
    {
        matin = (locale / 60) % 2 == 0;
        soir = !matin;
    }
    if (!matin && !soir)
    {
        return;
    }

    int32_t& dernierJour = matin ? jourDuBonjour : jourDuBonsoir;
    if (dernierJour == jour && !kEssaiSalutations)
    {
        return;   // déjà salué ce matin (ou ce soir)
    }

    // On ne coupe pas la parole : pas de salut pendant un Pomodoro, une sonnerie, un
    // réglage en cours, ni dans la demi-minute qui suit une demande.
    if (pomodoro.Running() || alarme.Ringing() || reglagesOuverts || alarmeEnReglage || secondesSansDemande < 30)
    {
        return;
    }

    if (!kEssaiSalutations)
    {
        dernierJour = jour;
        RetenirSalutations();
    }
    printf("SALUT|%s|%d h\n", matin ? "bonjour" : "bonsoir", heure);

    // Une note, le mot d'accueil avec un visage joyeux, puis la phrase du modèle.
    sons.Play(companion::audio::Sound::Feedback);
    QuitterVeille();
    ecran.HideCurves();
    ecran.HideForecast();
    secondesSansDemande = 0;   // la phrase reste à l'écran avant le retour de l'horloge
    ecran.SetFace(Face::Joyful);
    ecran.ShowPhrase(matin ? "Bonjour !" : "Bonsoir !");
    vTaskDelay(pdMS_TO_TICKS(2500));

    tuileAffichee = matin ? kTuileMeteo : kTuilePrevisions;
    demandeAffichee = matin ? "<intent=sortie>" : "<intent=prevision>";
    TraiterDemande(moteur, agent, demandeAffichee, esp_timer_get_time());
}

static void AppliquerChangementWeb()
{
    companion::web::WebSettings voulu;
    {
        std::lock_guard<std::mutex> verrou(verrouEtat);
        if (!changementWeb.has_value())
        {
            return;
        }

        voulu = *changementWeb;
    }

    // Les réglages du panneau Réglages.
    const bool reglagesChanges = voulu.volume != reglages.volume || voulu.brightness != reglages.brightness ||
                                 voulu.idleSeconds != reglages.idleSeconds || voulu.autoStandby != reglages.autoStandby ||
                                 voulu.offSeconds != reglages.offSeconds ||
                                 voulu.wakeOnMotion != reglages.wakeOnMotion || voulu.quotes != reglages.quotes ||
                                 voulu.greetings != reglages.greetings || voulu.flipped != reglages.flipped;
    if (reglagesChanges)
    {
        const bool volumeChange = voulu.volume != reglages.volume;
        reglages.volume = voulu.volume;
        reglages.brightness = voulu.brightness;
        reglages.idleSeconds = voulu.idleSeconds;
        reglages.autoStandby = voulu.autoStandby;
        reglages.offSeconds = voulu.offSeconds;
        reglages.wakeOnMotion = voulu.wakeOnMotion;
        reglages.quotes = voulu.quotes;
        reglages.greetings = voulu.greetings;
        reglages.flipped = voulu.flipped;
        AppliquerReglages();
        EnregistrerReglages();
        if (volumeChange)
        {
            sons.Play(companion::audio::Sound::Feedback);   // une note, pour entendre le nouveau volume
        }
    }

    // Le réveil.
    companion::tools::AlarmSettings reglage;
    reglage.enabled = voulu.alarmEnabled;
    reglage.hour = voulu.alarmHour;
    reglage.minute = voulu.alarmMinute;
    reglage.days = static_cast<uint8_t>(voulu.alarmDays);
    AppliquerAlarme(reglage);
    if (alarmeASauver)
    {
        EnregistrerAlarme();
    }

    // La plage de nuit.
    if (voulu.nightEnabled != nuitActive || voulu.nightFrom != nuitDebut || voulu.nightTo != nuitFin)
    {
        nuitActive = voulu.nightEnabled;
        nuitDebut = voulu.nightFrom;
        nuitFin = voulu.nightTo;
        nvs_handle_t memoire;
        if (nvs_open("companion", NVS_READWRITE, &memoire) == ESP_OK)
        {
            nvs_set_i32(memoire, "night_on", nuitActive ? 1 : 0);
            nvs_set_i32(memoire, "night_from", nuitDebut);
            nvs_set_i32(memoire, "night_to", nuitFin);
            nvs_commit(memoire);
            nvs_close(memoire);
        }
        printf("NUIT|reglage|%d|de %02d:%02d a %02d:%02d\n", nuitActive ? 1 : 0, nuitDebut / 60, nuitDebut % 60,
               nuitFin / 60, nuitFin % 60);
    }

    // L'humeur du visage : appliquée au passage suivant de SuivreHumeur, en moins d'une seconde.
    if (voulu.faceMood != humeurVisage)
    {
        humeurVisage = voulu.faceMood;
        nvs_handle_t memoire;
        if (nvs_open("companion", NVS_READWRITE, &memoire) == ESP_OK)
        {
            nvs_set_i32(memoire, "set_mood", humeurVisage ? 1 : 0);
            nvs_commit(memoire);
            nvs_close(memoire);
        }
        printf("HUMEUR|reglage|%d\n", humeurVisage ? 1 : 0);
    }

    // Le nom de la carte.
    if (voulu.name != NomCarte())
    {
        RenommerCarte(voulu.name);
    }

    // La copie pour la page est remise à jour, puis la demande est effacée : entre les
    // deux, la page voit toujours les valeurs qu'elle a envoyées.
    PublierReglagesWeb();
    {
        std::lock_guard<std::mutex> verrou(verrouEtat);
        changementWeb.reset();
    }

    // Un panneau ouvert sur la carte montre les nouvelles valeurs.
    if (reglagesChanges && reglagesOuverts)
    {
        ecran.ShowSettings(reglages, SurVolume, SurReglagesFermes, kDemandeReglages, AccesWeb());
    }
    if (ecran.AlarmShown())
    {
        ecran.ShowAlarm(AlarmePourEcran(), SurAlarme, kDemandeAlarmeChange, kDemandeAlarmeFermer);
        ecran.SetAlarmHint(TexteProchaineSonnerie(alarme.Settings()));
    }
}

// Recopie les mesures du moment pour la page web. Appelée à chaque nouvelle mesure et, de
// toute façon, toutes les dix secondes (sans capteur il n'y a jamais de mesure, mais la
// page doit quand même connaître le nom de la carte, le lieu et l'heure), par la tâche
// principale ; le serveur web lira cette copie quand un navigateur la demandera.
static void ActualiserEtatWeb()
{
    using companion::sensors::PressureTendency;
    const companion::sensors::PressureTrend& barometre = ambiance.Barometer();
    const PressureTendency tendance = barometre.Tendency();

    companion::web::WebStatus etat;
    etat.name = NomCarte();
    etat.city = meteo.City();
    etat.sensor = capteurPresent;
    etat.measured = mesureConnue;
    etat.temperatureTenths = derniereMesure.temperatureTenths;
    etat.humidity = derniereMesure.humidity;
    // Pendant la mise en chauffe du capteur de gaz, le niveau n'est pas encore fiable.
    etat.air = ambiance.IsWarmingUp() ? "" : companion::sensors::ToCorpusWord(derniereMesure.air);
    etat.pressureHpa = barometre.CurrentHpa();
    etat.trend = MotTendance(tendance);
    etat.trendDirection =
        tendance == PressureTendency::FallingFast || tendance == PressureTendency::Falling ? -1 :
        tendance == PressureTendency::RisingFast || tendance == PressureTendency::Rising ? 1 : 0;
    etat.windowOpen = fenetre.IsOpen();
    etat.epochSeconds = horloge.IsSet() ? static_cast<uint32_t>(time(nullptr)) : 0;
    etat.clockSet = horloge.IsSet();
    etat.utcOffsetSeconds = meteo.UtcOffsetSeconds();

    std::lock_guard<std::mutex> verrou(verrouEtat);
    etatWeb = etat;
}

// ---------------------------------------------------------------------------
// Le compteur de Pomodoros de la journée
// ---------------------------------------------------------------------------
// Le service compte les Pomodoros terminés depuis le démarrage. Pour que le compteur soit
// celui de la JOURNÉE, on retient en mémoire permanente le nombre atteint et le jour
// (clés « pomo_n » et « pomo_day », le jour étant le nombre de jours depuis 1970, à l'heure
// locale) :
//   - après un redémarrage le même jour, le compteur reprend où il en était ;
//   - quand la date change, il repart de zéro.
// Sans heure connue (pas de Wi-Fi), rien n'est retenu : le compteur vaut depuis le démarrage.
static int32_t jourDesPomodoros = -1;   // le jour en cours ; -1 tant que l'heure est inconnue

static void RetenirPomodoros()
{
    int64_t locale = 0;
    if (!HeureLocale(locale))
    {
        return;
    }

    nvs_handle_t memoire;
    if (nvs_open("companion", NVS_READWRITE, &memoire) == ESP_OK)
    {
        nvs_set_i32(memoire, "pomo_day", static_cast<int32_t>(locale / 86400));
        nvs_set_i32(memoire, "pomo_n", pomodoro.Completed());
        nvs_commit(memoire);
        nvs_close(memoire);
    }
    printf("POMODORO|retenu|%d termine(s) aujourd'hui\n", pomodoro.Completed());
}

// Appelée chaque seconde.
static void SuivreJourPomodoros()
{
    int64_t locale = 0;
    if (!HeureLocale(locale))
    {
        return;
    }

    const int32_t jour = static_cast<int32_t>(locale / 86400);
    if (jourDesPomodoros < 0)
    {
        // L'heure vient d'arriver : si des Pomodoros ont été retenus aujourd'hui, avant un
        // redémarrage, ils s'ajoutent à ceux terminés depuis.
        jourDesPomodoros = jour;
        nvs_handle_t memoire;
        if (nvs_open("companion", NVS_READONLY, &memoire) == ESP_OK)
        {
            int32_t jourRetenu = -1;
            int32_t nombre = 0;
            nvs_get_i32(memoire, "pomo_day", &jourRetenu);
            nvs_get_i32(memoire, "pomo_n", &nombre);
            nvs_close(memoire);
            if (jourRetenu == jour && nombre > 0)
            {
                pomodoro.Restore(pomodoro.Completed() + nombre);
                printf("POMODORO|repris|%d termine(s) aujourd'hui\n", pomodoro.Completed());
            }
        }
    }
    else if (jour != jourDesPomodoros)
    {
        // Minuit est passé : une nouvelle journée commence.
        jourDesPomodoros = jour;
        pomodoro.Restore(0);
        printf("POMODORO|nouvelle journee\n");
    }
}

static void Surveiller(LlmEngine& moteur, AgentRuntime& agent)
{
    // Avant tout : les réglages venus de la page web, le panneau du réveil s'il est ouvert,
    // puis le réveil lui-même, qui reçoit l'heure.
    AppliquerChangementWeb();
    SuivrePointAcces();
    SuivreKiwibi();
    SuivreEnergie();
    SynchroniserAlarme();
    SuivreAlarme();

    static int passages = 0;
    if (passages++ % 10 == 0)
    {
        ActualiserEtatWeb();
    }

    // 0. Le capteur d'ambiance : Tick() lance une mesure toutes les 10 secondes et lit son
    //    résultat au passage suivant, sans jamais bloquer.
    SuivreCapteur();

    // 0 bis. L'alerte d'aération : chaque nouvelle mesure est montrée à la politique
    //    d'alerte. Si elle dit « maintenant », la carte se pose à elle-même la demande de
    //    conseil sur l'air, comme si l'on avait appuyé sur la tuile : le modèle appelle le
    //    capteur et formule le conseil. L'horloge de veille, si elle est là, s'efface.
    if (nouvelleMesure)
    {
        nouvelleMesure = false;
        const int64_t secondes = esp_timer_get_time() / 1000000;

        // Le guetteur de fenêtre reçoit toutes les mesures, au dixième de degré. Il ne fait
        // que noter qu'un rappel est dû : il sera affiché plus bas, si aucune autre alerte
        // ne prend l'écran à cette même mesure.
        using companion::sensors::WindowEvent;
        const WindowEvent evenement = fenetre.Add(secondes, derniereMesure.temperatureTenths / 10.0f);
        ActualiserEtatWeb();   // la page web montrera cette mesure
        if (evenement != WindowEvent::None)
        {
            printf("FENETRE|%s|%.1f degres|ouverte depuis %d min\n",
                   evenement == WindowEvent::Opened ? "ouverte" : evenement == WindowEvent::Reminder ? "rappel" : "fermee",
                   derniereMesure.temperatureTenths / 10.0, fenetre.OpenMinutes());
            rappelFenetreEnAttente = evenement == WindowEvent::Reminder;
        }

        // La nuit, une alerte due est notée dans les logs et perdue : la politique d'alerte
        // la tient pour donnée, elle ne reviendra qu'après son délai habituel.
        const bool nuit = EstLaNuit();
        bool alerteDonnee = true;
        if (alertes.Update(derniereMesure.temperature, derniereMesure.humidity, derniereMesure.air, secondes))
        {
            printf("ALERTE|%s|%d degres|%d %%|cov=%s\n", companion::sensors::ToLogWord(alertes.LastAlert()),
                   derniereMesure.temperature, derniereMesure.humidity,
                   companion::sensors::ToCorpusWord(derniereMesure.air));
            if (nuit)
            {
                printf("ALERTE|tue|plage de nuit\n");
            }
            else
            {
                sons.Play(companion::audio::Sound::AirAlert);   // deux notes douces pour attirer l'œil
                QuitterVeille();
                secondesSansDemande = 0;   // la phrase reste une minute à l'écran avant le retour de l'horloge
                tuileAffichee = kTuileAir;
                demandeAffichee = "<intent=air_conseil>";
                TraiterDemande(moteur, agent, demandeAffichee, esp_timer_get_time());
            }
        }
        else if (alerteBarometre.Update(ambiance.Barometer(), secondes))
        {
            // 0 ter. L'alerte du baromètre, sur le même principe : la pression a beaucoup
            //    baissé, la carte se pose la demande « baromètre ». Le modèle appelle
            //    get_pressure, lit « chute » et formule l'avertissement. Le « else » évite
            //    deux alertes dans la même seconde : celle-ci attendra la mesure suivante.
            float variation = 0.0f;
            ambiance.Barometer().ObservedChange(variation);
            printf("ALERTE|barometre|%.1f hPa|%.1f hPa en %d min\n", ambiance.Barometer().CurrentHpa(), variation,
                   ambiance.Barometer().SpanMinutes());
            if (nuit)
            {
                printf("ALERTE|tue|plage de nuit\n");
            }
            else
            {
                sons.Play(companion::audio::Sound::AirAlert);
                QuitterVeille();
                secondesSansDemande = 0;
                tuileAffichee = kTuilePrevisions;
                demandeAffichee = "<intent=barometre>";
                TraiterDemande(moteur, agent, demandeAffichee, esp_timer_get_time());
            }
        }
        else
        {
            alerteDonnee = false;
        }

        // 0 quater. Le rappel « fenêtre ouverte », formulé par le modèle lui aussi. Il n'est
        //    donné que si la fenêtre est toujours vue ouverte (elle a pu être refermée
        //    entre-temps) et si l'écran est libre.
        if (rappelFenetreEnAttente && !alerteDonnee)
        {
            rappelFenetreEnAttente = false;
            if (fenetre.IsOpen() && nuit)
            {
                printf("FENETRE|rappel tu|plage de nuit\n");
            }
            else if (fenetre.IsOpen())
            {
                AfficherRappelFenetre(moteur, agent);
            }
        }
    }

    // 1. Le Pomodoro vient-il de se terminer ? Poll() ne rend true qu'une seule fois.
    if (pomodoro.Poll())
    {
        // Il est allé au bout : c'est la CARTE qui prend l'initiative de la demande.
        // Le modèle appellera stop_pomodoro(), qui comptera le Pomodoro et proposera une pause.
        printf("OUTIL|pomodoro termine\n");
        sons.Play(companion::audio::Sound::PomodoroDone);   // le son part tout de suite, la phrase suit
        tuileAffichee = kTuilePomodoro;
        TraiterDemande(moteur, agent, "<intent=pomodoro_stop;raison=fin>", esp_timer_get_time());

        // La carte est fière de toi : le visage rit et tressaute sous une pluie de confettis.
        // Le compteur du jour, que l'outil vient d'augmenter, est gardé en mémoire permanente.
        ecran.Celebrate();
        RetenirPomodoros();
    }

    // 1 bis. Le compteur de Pomodoros est celui de la journée : voir SuivreJourPomodoros.
    SuivreJourPomodoros();

    // 2. La tuile du Pomodoro : le temps restant et la barre de progression.
    //    "static" : ces variables gardent leur valeur d'un appel à l'autre (≈ un champ privé).
    static int dernierPomodoro = -1;
    const int restePomodoro = pomodoro.Running() ? pomodoro.RemainingSeconds() : -1;
    if (restePomodoro != dernierPomodoro)
    {
        AfficherProgression(kTuilePomodoro, restePomodoro, kPomodoroMinutes * kSecondesParMinute);
        dernierPomodoro = restePomodoro;
    }


    // 4. La barre d'état : l'icône du Wi-Fi, puis la date et l'heure. L'heure n'est affichée
    //    que si l'on connaît le décalage horaire du lieu (il arrive avec la météo).
    static int dernierWifi = -1;
    const int wifi = reseau.IsConnected() ? 1 : 0;
    if (wifi != dernierWifi)
    {
        ecran.SetWifiConnected(wifi == 1);
        if (wifi == 1)
        {
            // La connexion vient d'arriver (celle du démarrage, faite en arrière-plan) :
            // on lance l'horloge et on demande une première météo, qui donne aussi le
            // décalage horaire. Une à deux secondes, pendant lesquelles la tâche est prise.
            ApresConnexion();
        }

        dernierWifi = wifi;
    }

    static std::string derniereHeure;
    const std::string heure = meteo.UtcOffsetKnown() ? horloge.Format(meteo.UtcOffsetSeconds()) : std::string();
    if (heure != derniereHeure)
    {
        ecran.ShowClock(heure);
        derniereHeure = heure;
    }

    // 5. La météo, si c'est elle qui est à l'écran : sa légende vieillit (« il y a 3 min »),
    //    et au bout de 30 minutes on la redemande sans rien déranger.
    if (tuileAffichee == kTuileMeteo)
    {
        static std::string derniereLegende;
        const std::string legende = Legende();
        if (legende != derniereLegende)
        {
            ecran.ShowCaption(legende);
            derniereLegende = legende;
        }

        static int64_t dernierEssai = 0;
        const int64_t maintenant = esp_timer_get_time();
        if (reseau.IsConnected() && meteo.AgeSeconds() >= kRafraichirMeteoSecondes &&
            (maintenant - dernierEssai) / 1000000 >= kReessayerMeteoSecondes)
        {
            dernierEssai = maintenant;
            printf("OUTIL|meteo rafraichie|age %d s\n", meteo.AgeSeconds());
            TraiterDemande(moteur, agent, demandeAffichee, maintenant, /*discret*/ true);
        }
    }
}

// ---------------------------------------------------------------------------
// Fonctions des boutons de l'écran de visée. Tâche LVGL : déposer ou lever un
// drapeau, rien d'autre.
// ---------------------------------------------------------------------------
static bool SurBoutonWifi(int /*numero*/)
{
    return DeposerDemande(kDemandeWifi);
}

static bool SurAnnuler(int numero)
{
    // Les deux boutons du bas ferment la visée ; « Oublier » lève en plus son drapeau.
    if (numero == kBoutonOublier)
    {
        oubliDemande.store(true);
    }

    viseeAnnulee.store(true);
    return true;
}

// ---------------------------------------------------------------------------
// La visée : la caméra tourne, son image s'affiche, et l'on cherche un code QR
// de partage Wi-Fi dans chaque image. S'exécute dans la tâche du LLM, qui ne
// fait rien d'autre pendant ce temps (le Pomodoro est surveillé après).
// ---------------------------------------------------------------------------
static void ViserCodeWifi()
{
    if (!wifiDemarre.load())
    {
        // La tâche de démarrage du Wi-Fi travaille encore : on ne la dérange pas.
        ecran.ShowPhrase("Je me connecte encore, r\xC3\xA9" "essaie dans un instant.");
        return;
    }

    if (!wifiPret.load())
    {
        ecran.ShowPhrase("Ma puce Wi-Fi ne r\xC3\xA9pond pas.");
        ecran.SetFace(Face::Worried);
        return;
    }

    viseeAnnulee.store(false);
    oubliDemande.store(false);
    if (!camera.Start())
    {
        ecran.ShowPhrase("Ma cam\xC3\xA9ra ne r\xC3\xA9pond pas.");
        ecran.SetFace(Face::Worried);
        return;
    }

    const size_t taille = static_cast<size_t>(camera.Width()) * camera.Height();
    auto* image = static_cast<uint8_t*>(heap_caps_malloc(taille, MALLOC_CAP_SPIRAM));
    if (image == nullptr || !lecteurQr.Init(camera.Width(), camera.Height()))
    {
        heap_caps_free(image);   // sans effet si image vaut nullptr
        camera.Stop();
        return;
    }

    // Le texte sous l'image. Il change selon ce que la carte voit.
    const char* const kConsigne = "Place le code QR du Wi-Fi face \xC3\xA0 la cam\xC3\xA9ra.";
    std::string texte = kConsigne;

    int64_t debut = esp_timer_get_time();
    int images = 0;
    int reperes = 0;          // images où un code a été repéré
    int64_t microsLecture = 0;
    bool connecte = false;

    while (!connecte && !viseeAnnulee.load() && (esp_timer_get_time() - debut) / 1000 < kViseeMaxMs)
    {
        if (!camera.Grab(image, taille))
        {
            break;
        }

        // Éclaircir l'image : utile à l'œil, sans gêner le lecteur de codes.
        companion::vision::StretchContrast(image, taille);

        // Chercher un code dans l'image.
        std::string contenu;
        int trouves = 0;
        const int64_t avant = esp_timer_get_time();
        const bool lu = lecteurQr.Decode(image, contenu, trouves);
        microsLecture += esp_timer_get_time() - avant;
        images++;
        reperes += trouves > 0 ? 1 : 0;

        if (!lu)
        {
            // Un code repéré mais pas lu : trop flou, trop loin ou trop près.
            texte = trouves > 0 ? "Je vois un code : rapproche ou \xC3\xA9loigne un peu le t\xC3\xA9l\xC3\xA9phone." : kConsigne;
            ecran.ShowViewfinder(image, camera.Width(), camera.Height(), texte, SurAnnuler, kBoutonAnnuler, kBoutonOublier);
            vTaskDelay(pdMS_TO_TICKS(20));   // laisser l'écran se dessiner
            continue;
        }

        // Un code est lu. ATTENTION : "contenu" contient le mot de passe, il ne va
        // JAMAIS dans un log ni à l'écran.
        companion::wifi::WifiCredentials identifiants;
        std::string probleme;
        if (!companion::wifi::WifiQrParser::TryParse(contenu, identifiants, probleme))
        {
            ESP_LOGW(TAG, "Code QR lu mais refuse : %s", probleme.c_str());
            texte = companion::wifi::WifiQrParser::IsWifiQr(contenu)
                        ? "Ce code Wi-Fi n'est pas utilisable."
                        : "Ce code n'est pas un partage Wi-Fi.";
            ecran.ShowViewfinder(image, camera.Width(), camera.Height(), texte, SurAnnuler, kBoutonAnnuler, kBoutonOublier);
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }

        // Réseau lu : on fige l'image, on arrête la caméra et on se connecte.
        ecran.ShowViewfinder(image, camera.Width(), camera.Height(),
                             "R\xC3\xA9seau lu : " + identifiants.ssid + ". Connexion...", SurAnnuler, kBoutonAnnuler, kBoutonOublier);
        camera.Stop();

        const companion::wifi::WifiState etat = reseau.Connect(identifiants);
        printf("WIFI|connexion|%s\n", companion::wifi::WifiService::Describe(etat));
        if (etat == companion::wifi::WifiState::Connected)
        {
            connecte = true;
            break;
        }

        // Échec : le dire, laisser le temps de lire, puis reprendre la visée.
        ecran.SetViewfinderText(std::string(companion::wifi::WifiService::Describe(etat)) + ". Montre-moi le code \xC3\xA0 nouveau.");
        vTaskDelay(pdMS_TO_TICKS(3000));
        if (!camera.Start())
        {
            break;
        }

        debut = esp_timer_get_time();   // un nouveau délai complet
    }

    const double secondes = (esp_timer_get_time() - debut) / 1e6;
    printf("VISEE|%d images|%.1f s|%.1f images par seconde|code repere dans %d images|lecture %.0f ms par image|%s\n",
           images, secondes, images / secondes, reperes, images > 0 ? microsLecture / 1000.0 / images : 0.0,
           connecte ? "connecte" : (viseeAnnulee.load() ? "annulee" : "delai ecoule"));
    ESP_LOGI(TAG, "Pile de la tache LLM apres la visee : %u octets jamais utilises",
             static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));

    heap_caps_free(image);
    camera.Stop();
    ecran.HideViewfinder();

    if (oubliDemande.load())
    {
        reseau.Forget();
        meteo.ForgetLocation();
        ecran.SetFace(Face::Serene);
        ecran.ShowPhrase("J'ai oubli\xC3\xA9 le r\xC3\xA9seau Wi-Fi.");
    }

    if (connecte)
    {
        // Nouveau réseau, donc peut-être nouveau lieu : la position sera redemandée.
        meteo.ForgetLocation();
    }

    ecran.SetWifiConnected(reseau.IsConnected());
    if (connecte || oubliDemande.load())
    {
        // La phrase qui suit vient du code, pas d'une tuile : pas de légende.
        tuileAffichee = kAucuneTuile;
        ecran.ShowCaption("");
        ecran.SetSelectedTile(tuileAffichee);   // plus aucune tuile active
    }

    if (connecte)
    {
        ApresConnexion();
        // Phrase écrite par le code : le modèle n'a appris aucune phrase pour cet événement.
        ecran.SetFace(Face::Joyful);
        ecran.ShowPhrase("Je suis connect\xC3\xA9 au r\xC3\xA9seau " + reseau.Ssid() + " !");
    }
}

// Traite une demande sortie de la file : la visée du code Wi-Fi, ou une demande pour le modèle.
static void Traiter(LlmEngine& moteur, AgentRuntime& agent, const Demande& demande)
{
    if (demande.tuile == kDemandeWifi)
    {
        ViserCodeWifi();
        return;
    }

    if (demande.tuile == kDemandeReveil)
    {
        // On a touché l'horloge de veille ou refermé les courbes : l'écran a déjà réagi
        // tout seul. Il reste à réveiller le visage, s'il dormait.
        if (enVeille)
        {
            enVeille = false;
            ecran.SetFace(Face::Serene);
        }
        return;
    }

    if (demande.tuile == kTuilePrevisions)
    {
        AfficherPrevisions(agent);   // le code dessine, le modèle commente
        ecran.SetBusy(false);
        return;
    }

    if (demande.tuile == kTuileReglages)
    {
        OuvrirReglages();
        ecran.SetBusy(false);
        return;
    }

    if (demande.tuile == kDemandeAccueil && !capteurPresent)
    {
        // Le premier mot de la carte parle d'habitude de l'air de la pièce. Sans capteur,
        // c'est le code qui dit bonjour, et qui explique les deux tuiles pâles.
        tuileAffichee = kAucuneTuile;
        ecran.ShowPhrase("Bonjour ! Mon capteur d'ambiance n'est pas branch\xC3\xA9.");
        ecran.ShowCaption("");
        ecran.SetBusy(false);
        return;
    }

    if (demande.tuile == kDemandeAlarmeOuvrir)
    {
        OuvrirAlarme();
        return;
    }

    if (demande.tuile == kDemandeAlarmeChange || demande.tuile == kDemandeAlarmeFermer)
    {
        SynchroniserAlarme();   // relit le panneau ; l'enregistre s'il vient d'être refermé
        return;
    }

    if (demande.tuile == kDemandeAlarmeArret || demande.tuile == kDemandeAlarmeReport)
    {
        RepondreAlarme(demande.tuile == kDemandeAlarmeReport);
        return;
    }

    if (demande.tuile == kDemandeReglages)
    {
        FermerReglages();       // on a touché « Fermer » : garder les valeurs choisies
        return;
    }

    if (demande.tuile == kDemandeMessageArrive)
    {
        // Un message vient d'arriver : une petite mélodie, et il passe à l'écran s'il est
        // en tête de file. (Toute demande sort aussi la carte de la veille et rallume l'écran.)
        // La nuit, il arrive en silence : l'écran le montre une minute, puis se rendort.
        // Un rappel, lui, sonne à toute heure : c'est son rôle.
        if (!EstLaNuit() || sonRappelDu)
        {
            sons.Play(companion::audio::Sound::Message);
        }
        sonRappelDu = false;
        AfficherMessage();
        return;
    }

    if (demande.tuile == kDemandeMessageVu)
    {
        MessageVu();
        return;
    }

    if (demande.tuile == kTuileCourbes)
    {
        // Pas de modèle ici : le code dessine. L'appui a grisé les tuiles ; on les rend.
        AfficherCourbes();
        ecran.SetBusy(false);
        return;
    }

    if (demande.tuile == kDemandeCapot)
    {
        // La page « sous le capot » pose une demande : même traitement qu'une tuile, avec
        // la légende de la tuile qui y correspond (aucune pour les prévisions).
        const IntentionCapot& choix = kIntentionsCapot[intentionCapot.load()];
        const std::string nom = choix.nom;
        tuileAffichee = choix.tuile;

        // Deux cas où le modèle appellerait un outil qui n'a rien à rendre : le code le dit
        // lui-même, par une phrase, sans déranger le modèle.
        //  - « demain » et « parapluie » relisent les prévisions déjà obtenues : on les
        //    demande d'abord (une à deux secondes la première fois) ;
        //  - le baromètre ne connaît sa tendance qu'après une heure de mesures.
        const char* empechement = nullptr;
        if (nom == "prevision" || nom == "parapluie")
        {
            ecran.SetBusy(true);
            companion::wifi::Forecast previsions;
            if (!reseau.IsConnected())
            {
                empechement = "Il me faut le Wi-Fi pour les pr\xC3\xA9visions.";
            }
            else if (!meteo.GetForecast(previsions))
            {
                empechement = "Je n'arrive pas \xC3\xA0 obtenir les pr\xC3\xA9visions.";
            }
        }
        else if (nom == "barometre" &&
                 ambiance.Barometer().Tendency() == companion::sensors::PressureTendency::Unknown)
        {
            empechement = "Il me faut une heure de mesures pour conna\xC3\xAEtre la tendance du barom\xC3\xA8tre.";
        }
        if (empechement != nullptr)
        {
            PublierEmpechement(std::string("<intent=") + choix.nom + ">", empechement);
            ecran.ShowPhrase(empechement);
            ecran.ShowCaption("");
            ecran.SetSelectedTile(tuileAffichee);
            ecran.SetBusy(false);
            return;
        }

        demandeAffichee = std::string("<intent=") + choix.nom + ">";
        demandeDeLaPage = true;
        TraiterDemande(moteur, agent, demandeAffichee, demande.instantMicros);
        demandeDeLaPage = false;
        return;
    }

    // La tuile et la demande sont retenues AVANT le traitement : la légende en dépend.
    // (La demande d'accueil, numéro -1, parle de l'air : elle prend la légende de cette tuile.)
    tuileAffichee = demande.tuile == kDemandeAccueil ? kTuileAir : demande.tuile;
    demandeAffichee = DemandePourTuile(demande.tuile);
    TraiterDemande(moteur, agent, demandeAffichee, demande.instantMicros);
}

// ---------------------------------------------------------------------------
// Essai de la caméra (kEssaiCamera) : la met en route, prend quelques images et écrit
// dans les logs de quoi juger sans voir l'image — sa taille, le temps pris, et la
// luminosité moyenne, la plus sombre et la plus claire. Une image toute noire (0 partout)
// ou toute identique trahit une caméra qui ne livre rien.
// ---------------------------------------------------------------------------
static void EssayerCamera()
{
    if (!camera.Start())
    {
        printf("CAMERA|echec\n");
        return;
    }

    const size_t taille = static_cast<size_t>(camera.Width()) * camera.Height();
    // L'image grise va en PSRAM : 400 x 400 = 160 Ko, trop pour la RAM interne.
    auto* image = static_cast<uint8_t*>(heap_caps_malloc(taille, MALLOC_CAP_SPIRAM));
    if (image == nullptr)
    {
        printf("CAMERA|plus de memoire\n");
        return;
    }

    for (int essai = 0; essai < 5; essai++)
    {
        // Laisser à l'exposition automatique le temps de se régler entre deux images.
        vTaskDelay(pdMS_TO_TICKS(300));
        const int64_t debut = esp_timer_get_time();
        const bool ok = camera.Grab(image, taille);
        const int ms = static_cast<int>((esp_timer_get_time() - debut) / 1000);

        uint32_t somme = 0;
        uint8_t mini = 255;
        uint8_t maxi = 0;
        for (size_t i = 0; i < taille; i++)
        {
            somme += image[i];
            mini = std::min(mini, image[i]);
            maxi = std::max(maxi, image[i]);
        }

        printf("CAMERA|%s|%dx%d|%d ms|moyenne=%u|min=%u|max=%u\n", ok ? "ok" : "echec",
               camera.Width(), camera.Height(), ms,
               static_cast<unsigned>(somme / taille), static_cast<unsigned>(mini), static_cast<unsigned>(maxi));
    }

    heap_caps_free(image);
    camera.Stop();
}

// ---------------------------------------------------------------------------
// Essai du branchement du capteur (kEssaiCapteur).
//
// Le bus I2C, c'est deux fils (données et horloge) partagés par plusieurs appareils ;
// chacun a un numéro, son « adresse ». Sur cette carte, le bus des broches 7 et 8 porte
// déjà le tactile, la caméra et la puce audio.
//
// Le BME680 répond à l'adresse 0x76 ou 0x77 (selon l'interrupteur du module). Sa case
// mémoire 0xD0 (« registre d'identité ») contient toujours 0x61 : la lire prouve que
// c'est bien lui, et que les données circulent dans les deux sens.
//
// On pose la question kEssais fois à chaque adresse : un capteur bien branché répond
// 0x61 à chaque fois.
//
// (Une première version faisait le tour de toutes les adresses avec i2c_master_probe.
// Sur cette carte, ce tour donne des dizaines de réponses parasites, même sans rien de
// branché, et a provoqué un plantage du pilote : il a été retiré.)
// ---------------------------------------------------------------------------
static void EssayerCapteur()
{
    // Le bus est déjà ouvert par l'écran (pour le tactile) : on le réutilise.
    bsp_i2c_init();
    const i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if (bus == nullptr)
    {
        printf("CAPTEUR|bus I2C indisponible\n");
        return;
    }

    constexpr int kEssais = 5;
    bool trouve = false;

    for (const uint16_t adresse : {uint16_t{0x76}, uint16_t{0x77}})
    {
        // « Ouvrir » l'appareil : dire au pilote son adresse et la vitesse (100 kHz).
        i2c_device_config_t reglages = {};
        reglages.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        reglages.device_address = adresse;
        reglages.scl_speed_hz = 100000;

        i2c_master_dev_handle_t appareil = nullptr;
        if (i2c_master_bus_add_device(bus, &reglages, &appareil) != ESP_OK)
        {
            printf("CAPTEUR|0x%02X|ouverture impossible\n", adresse);
            continue;
        }

        int reconnus = 0;   // nombre de réponses 0x61
        int reponses = 0;   // nombre de réponses, quelles qu'elles soient
        uint8_t derniere = 0;
        for (int essai = 0; essai < kEssais; essai++)
        {
            // On envoie le numéro du registre (0xD0), puis on lit un octet en retour.
            const uint8_t registre = 0xD0;
            uint8_t identite = 0;
            if (i2c_master_transmit_receive(appareil, &registre, 1, &identite, 1, 100) == ESP_OK)
            {
                reponses++;
                derniere = identite;
                // 0x61 = BME680 (et BME688) ; 0x60 = BME280 ; 0x58 = BMP280.
                if (identite == 0x61) { reconnus++; }
            }
            vTaskDelay(pdMS_TO_TICKS(50));
        }
        i2c_master_bus_rm_device(appareil);

        printf("CAPTEUR|0x%02X|%d reponse(s) sur %d|%d fois l'identite 0x61|derniere valeur 0x%02X\n",
               adresse, reponses, kEssais, reconnus, derniere);
        trouve = trouve || reconnus == kEssais;
    }

    printf("CAPTEUR|%s\n", trouve ? "BME680 reconnu" : "aucun BME680 trouve");
}

// ---------------------------------------------------------------------------
// Essai automatique du Pomodoro (kEssaiOutils), avec des minutes de 1 seconde :
// chaque demande passe par l'agent, et on laisse le temps s'écouler entre deux.
// Les lignes TUILE| et OUTIL| des logs montrent ce qui s'est passé.
// ---------------------------------------------------------------------------
static void EssayerOutils(LlmEngine& moteur, AgentRuntime& agent)
{
    // Attend "secondes" en surveillant le Pomodoro, comme le fait la boucle normale.
    const auto attendre = [&](int secondes) {
        for (int i = 0; i < secondes * 4; i++)
        {
            vTaskDelay(pdMS_TO_TICKS(250));
            Surveiller(moteur, agent);
        }
    };
    const auto demander = [&](int tuile) {
        TraiterDemande(moteur, agent, DemandePourTuile(tuile), esp_timer_get_time());
    };

    printf("OUTIL|debut de l'essai|%d s par minute\n", kSecondesParMinute);

    demander(kTuilePomodoro);       // Pomodoro de 25 « minutes » : aucun terminé avant lui
    attendre(27);                   // … il va au bout : la carte demande elle-même l'arrêt

    demander(kTuilePomodoro);       // un deuxième
    attendre(3);
    demander(kTuilePomodoro);       // … interrompu : la même tuile l'arrête

    printf("OUTIL|fin de l'essai|%d pomodoro(s) termine(s)\n", pomodoro.Completed());

    // L'essai ne laisse pas de faux Pomodoros au compteur de la journée : ce qu'il a fait
    // retenir en mémoire permanente est effacé, et le compteur repart de zéro.
    nvs_handle_t memoire;
    if (nvs_open("companion", NVS_READWRITE, &memoire) == ESP_OK)
    {
        nvs_erase_key(memoire, "pomo_day");
        nvs_erase_key(memoire, "pomo_n");
        nvs_commit(memoire);
        nvs_close(memoire);
    }
    pomodoro.Restore(0);
}

// ---------------------------------------------------------------------------
// La tâche du LLM. Une tâche FreeRTOS ≈ un thread ; sa fonction ne doit jamais
// se terminer par "return" : elle boucle, ou elle se supprime elle-même.
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// Essai kEssaiCaptures : fait défiler les écrans du compagnon et photographie
// chacun. Les demandes sont traitées directement, comme si l'on avait touché les
// tuiles ; rien n'est simulé, ce sont les vraies mesures et le vrai modèle.
// L'écran de visée du code Wi-Fi n'y est pas : il montrerait l'image de la caméra.
// ---------------------------------------------------------------------------
static void CapturerEcrans(LlmEngine& moteur, AgentRuntime& agent)
{
    // Laisse aux fondus et aux animations le temps de finir, puis photographie.
    const auto photographier = [](const char* nom) {
        vTaskDelay(pdMS_TO_TICKS(1500));
        ecran.WriteScreenshot(nom);
    };
    const auto toucher = [&](int tuile) { Traiter(moteur, agent, Demande{tuile, esp_timer_get_time()}); };

    // Sortir de la veille si elle a eu le temps de s'installer.
    QuitterVeille();
    ecran.HideCurves();
    ecran.HideForecast();
    FermerReglages();
    ecran.SetFace(Face::Serene);

    toucher(kTuileAir);
    photographier("air");

    toucher(kTuileMeteo);
    photographier("meteo");

    // Le Pomodoro : on le lance, on laisse passer quelques secondes pour que la tuile
    // montre le temps restant, on photographie, puis on l'arrête.
    toucher(kTuilePomodoro);
    for (int i = 0; i < 5; i++)
    {
        vTaskDelay(pdMS_TO_TICKS(1000));
        Surveiller(moteur, agent);
    }
    photographier("pomodoro");
    toucher(kTuilePomodoro);

    toucher(kTuilePrevisions);
    photographier("previsions");
    ecran.HideForecast();

    toucher(kTuileCourbes);
    photographier("courbes");
    ecran.HideCurves();

    toucher(kTuileReglages);
    photographier("reglages");
    FermerReglages();

    // Le réveil : son panneau, puis l'écran de sonnerie. On montre un réglage d'exemple
    // (7 h, du lundi au vendredi) sans toucher au vrai : rien n'est relu ni enregistré.
    companion::ui::CompanionScreen::Alarm exemple;
    exemple.enabled = true;
    ecran.ShowAlarm(exemple, SurAlarme, kDemandeAlarmeChange, kDemandeAlarmeFermer);
    companion::tools::AlarmSettings reglageExemple;
    reglageExemple.enabled = true;
    ecran.SetAlarmHint(TexteProchaineSonnerie(reglageExemple));
    photographier("reveil");
    ecran.HideAlarm();

    ecran.ShowRinging("07:00", horloge.FormatDate(meteo.UtcOffsetSeconds()), SurAlarme, kDemandeAlarmeArret,
                      kDemandeAlarmeReport);
    photographier("sonnerie");
    ecran.HideRinging();

    // Les messages : un mot écrit à la main, puis l'annonce d'un programme. Des exemples
    // montrés par l'écran seul : rien n'entre dans la file.
    {
        using Vue = companion::ui::CompanionScreen::MessageView;
        Vue mot;
        mot.header = "Message 1 / 2";
        mot.time = "18:42";
        mot.text = "N\xE2\x80\x99oublie pas le pain en rentrant\xC2\xA0!";
        ecran.ShowMessage(mot, nullptr, 0);
        photographier("message");

        // Un dessin : l'écran le rejoue trait par trait, on attend qu'il ait fini.
        Vue dessin;
        dessin.header = "Dessin 1 / 2";
        dessin.time = "18:44";
        dessin.text = "Bon retour \xC3\xA0 la maison\xC2\xA0!";
        static const char kDessinExemple[] =
            "03cd73c82aa82aad73cd7.42e867346b886.166d766a882a882d7.18e96a096a0a88ea88e96.2e330e237df3dda42d445cd4"
            "6c645c042bb3db837b730b829bb23c01ec61bcd1ad41bda1edf23e229e330.2eb30f730.2e245eb4e.2cd4ecd5a.2b845af4"
            "e.2af30a330.2b81baf12.2cd12cd06.2e21beb12.308de14e420de2ce438de44e450de5ce468de74e480de8ce498dea4e4b"
            "0debce4c8ded4e4e0deece4f8de.5342e352a3b2346224e2a4e35463f3b493550345333502d49223f1a351a2a22222d23332"
            "a342e.4d6c4.3d6c8d6de";
        std::vector<companion::tools::DrawingStroke> traitsExemple;
        companion::tools::DecodeDrawing(kDessinExemple, traitsExemple);
        for (const companion::tools::DrawingStroke& trait : traitsExemple)
        {
            auto& copie = dessin.strokes.emplace_back();
            copie.color = trait.color;
            for (const companion::tools::DrawingPoint& point : trait.points)
            {
                copie.points.push_back({point.x, point.y});
            }
        }
        ecran.ShowMessage(dessin, nullptr, 0);
        vTaskDelay(pdMS_TO_TICKS(4000));
        photographier("dessin");

        Vue annonce;
        annonce.header = "Annonce";
        annonce.time = "18:47";
        annonce.text = "Compilation termin\xC3\xA9" "e";
        annonce.detail = "465 tests verts en 2 min 14 s";
        annonce.badge = Vue::Badge::Ok;
        ecran.ShowMessage(annonce, nullptr, 0);
        photographier("annonce");

        annonce.text = "Tests en \xC3\xA9" "chec";
        annonce.detail = "3 tests rouges sur 465";
        annonce.badge = Vue::Badge::Error;
        ecran.ShowMessage(annonce, nullptr, 0);
        photographier("annonce-echec");
        ecran.HideMessage();
    }

    // L'horloge de veille, sous ses deux aspects. L'aspect retenu en mémoire permanente
    // n'est pas modifié : on le remet à la fin.
    ecran.SetIdleClockAnalog(false);
    citationVeille = citations.Next();
    if (citationVeille.empty())
    {
        citationVeille = "Le doute est le commencement de la sagesse.";   // réserve vide : un exemple
    }
    texteVeille.clear();
    AfficherVeille();
    photographier("horloge");
    ecran.SetIdleClockAnalog(true);
    photographier("horloge-analogique");
    ecran.SetIdleClockAnalog(aspectRetenu);
    QuitterVeille();

    printf("CAPTURES_FIN\n");
}

// ---------------------------------------------------------------------------
// Essai kEssaiScenes : montre et photographie les douze scènes météo, sans réseau ni
// modèle. La phase de la lune change d'une scène de nuit à l'autre, pour les voir toutes.
// ---------------------------------------------------------------------------
static void CapturerScenes()
{
    static const char* const kNoms[6] = {"soleil", "nuages", "pluie", "neige", "orage", "brouillard"};
    int phase = 1;
    for (int ciel = 0; ciel < 6; ciel++)
    {
        for (const bool nuit : {false, true})
        {
            companion::ui::WeatherSceneSpec scene;
            scene.sky = static_cast<companion::ui::Sky>(ciel);
            scene.night = nuit;
            scene.moonPhase = phase;
            ecran.ShowPhrase(std::string("Sc\xC3\xA8ne : ") + kNoms[ciel] + (nuit ? ", de nuit." : ", de jour."), /*keepScene*/ true);
            ecran.ShowWeatherScene(scene);
            if (nuit)
            {
                phase = phase % 7 + 1;   // de 1 à 7 : la nouvelle lune (0) n'a rien à montrer
            }

            // Le temps de voir l'animation à l'œil, puis la photographie.
            vTaskDelay(pdMS_TO_TICKS(4000));
            const std::string nom = std::string("scene-") + kNoms[ciel] + (nuit ? "-nuit" : "-jour");
            ecran.WriteScreenshot(nom.c_str());
        }
    }

    printf("CAPTURES_FIN\n");
}

// ---------------------------------------------------------------------------
// Essai kEssaiVisages : montre et photographie le visage dans tous ses états, sans réseau
// ni modèle.
// ---------------------------------------------------------------------------
static void CapturerVisages()
{
    using companion::ui::FaceDecor;
    using companion::ui::Mood;

    // Une étape : ce qu'on règle, le temps laissé à l'animation, le nom de la copie d'écran.
    struct Etape
    {
        const char* nom;
        const char* phrase;
        Face visage;
        Mood humeur;
        FaceDecor decor;
        int attenteMs;
    };
    static const Etape kEtapes[] = {
        {"visage-bonnet", "On respire bien ici : 24 degr\xC3\xA9s et 29 % d'humidit\xC3\xA9.", Face::Serene, Mood::None, FaceDecor::WinterHat, 1200},
        {"visage-lunettes", "D\xC3\xA9" "cor : les lunettes de soleil.", Face::Serene, Mood::None, FaceDecor::Sunglasses, 1200},
        {"visage-confettis", "D\xC3\xA9" "cor : les confettis.", Face::Joyful, Mood::None, FaceDecor::Confetti, 3000},
        {"visage-chaud", "Humeur : il fait chaud.", Face::Serene, Mood::Hot, FaceDecor::None, 600},
        {"visage-rire", "Expression : le rire.", Face::Laughing, Mood::None, FaceDecor::None, 1000},
        {"visage-boude", "Expression : il boude.", Face::Sulking, Mood::None, FaceDecor::None, 1000},
        {"visage-sursaut", "Expression : le sursaut.", Face::Startled, Mood::None, FaceDecor::None, 1000},
        {"visage-baille", "Expression : le b\xC3\xA2illement.", Face::Yawning, Mood::None, FaceDecor::None, 1000},
        {"visage-dort", "Expression : il dort.", Face::Sleepy, Mood::None, FaceDecor::None, 2000},
    };

    for (const Etape& etape : kEtapes)
    {
        ecran.ShowPhrase(etape.phrase);
        ecran.SetFace(etape.visage);
        ecran.SetMood(etape.humeur);
        ecran.SetFaceDecor(etape.decor);
        vTaskDelay(pdMS_TO_TICKS(etape.attenteMs));
        ecran.WriteScreenshot(etape.nom);
    }

    // Retour à la normale : SuivreHumeur remettra l'humeur et le décor du moment.
    ecran.SetFace(Face::Serene);
    ecran.SetMood(Mood::None);
    ecran.SetFaceDecor(FaceDecor::None);
    humeurMontree = Mood::None;
    decorMontre = FaceDecor::None;
    printf("CAPTURES_FIN\n");
}

static void TacheLlm(void* /*parametre inutilise*/)
{
    // make_unique : l'objet est créé sur le tas et détruit automatiquement.
    // Le moteur contient plusieurs objets ; inutile d'encombrer la pile de la tâche.
    auto moteur = std::make_unique<LlmEngine>();

    if (kEssaiCapteur)
    {
        EssayerCapteur();
    }

    if (kBancMatMul)
    {
        BancMatMul();
    }

    // La tâche ouvrière vit sur le cœur 0 ; celle-ci (le LLM) est sur le cœur 1.
    using companion::llm::ParallelRunner;
    if (kDeuxCoeurs) { ParallelRunner::Instance().Start(0); }

    if (kControleAuDemarrage)
    {
        // Réglages retenus après mesure : poids copiés en PSRAM (et deux cœurs si kDeuxCoeurs).
        // Mesurer() charge le modèle, puis fait traiter à l'agent les cas de contrôle.
        Mesurer(*moteur, WeightsLocation::Psram, BufferLocation::Psram,
                kDeuxCoeurs ? "deux coeurs" : "un coeur", true);
    }
    else
    {
        moteur->Load("model", "tokenizer", WeightsLocation::Psram, BufferLocation::Psram);
    }

    if (!moteur->IsLoaded())
    {
        // Sans modèle, rien à faire : on le dit à l'écran et la tâche s'arrête.
        ecran.ShowPhrase("Je ne trouve pas mon mod\xC3\xA8le.");
        ecran.ShowCaption("");
        printf("FIN\n");
        vTaskDelete(nullptr);
    }

    if (kControleAuDemarrage && kMesureComplete)
    {
        // Les autres réglages, pour comparer : mêmes réponses attendues, seule la vitesse change.
        ParallelRunner::Instance().SetEnabled(false);
        Mesurer(*moteur, WeightsLocation::Psram, BufferLocation::Psram, "un coeur", false);
        Mesurer(*moteur, WeightsLocation::Flash, BufferLocation::Psram, "un coeur, poids lus dans la flash", false);
        Mesurer(*moteur, WeightsLocation::Psram, BufferLocation::InternalRam, "un coeur, tampons en RAM interne", false);
        ParallelRunner::Instance().SetEnabled(true);
    }

    if (kControleAuDemarrage)
    {
        // Les cas d'essai du remplacement des marqueurs : écrits dans les logs, pas à l'écran.
        for (const CasMarqueur& cas : kCasMarqueurs)
        {
            RemplacerMarqueurs(cas.entree, cas.phrase);
        }
    }

    if (kMesureFluidite)
    {
        MesurerFluidite(*moteur);
    }

    // L'orchestrateur des tuiles, avec les VRAIS outils. Créé ici, une fois le modèle chargé
    // pour de bon. (Le contrôle de démarrage, lui, garde des faux outils : il lui faut des
    // valeurs connues d'avance pour être comparé au PC.)
    AgentRuntime agent(*moteur, kOutilsReels);
    moteurReleve = moteur.get();   // à partir d'ici, chaque réponse est relevée pour la page web

    if (kEssaiOutils)
    {
        EssayerOutils(*moteur, agent);
    }

    if (kEssaiCamera)
    {
        EssayerCamera();
    }

    // Les mesures d'avant le redémarrage, relues dans la flash : les courbes reprennent.
    ChargerHistorique();

    // Le capteur d'ambiance, sur le bus I2C de la carte (celui du tactile). S'il est absent,
    // la carte continue : la tuile Air le dira.
    capteurPresent = ambiance.Init(bsp_i2c_get_handle());

    // La puce d'énergie, sur le même bus : câble USB et batterie.
    DemarrerEnergie(bsp_i2c_get_handle());

    // Le détecteur de mouvement : la broche est préparée même s'il n'est pas branché.
    printf("MOUVEMENT|broche %d|%s\n", kBrocheMouvement, mouvement.Init(kBrocheMouvement) ? "prete" : "echec");
    if (capteurPresent)
    {
        // Une première mesure tout de suite, pour que la phrase d'accueil ait des valeurs :
        // on la lance, on lui laisse le temps de se faire, on la lit.
        SuivreCapteur();
        vTaskDelay(pdMS_TO_TICKS(companion::sensors::Bme680::kMeasureMilliseconds + 50));
        SuivreCapteur();
    }
    else
    {
        printf("CAPTEUR|absent\n");
    }

    // Le Wi-Fi démarre de son côté (TacheWifi, lancée par app_main) : on ne l'attend pas.
    // Surveiller() verra la connexion arriver et lancera alors l'horloge et la météo.
    // Seuls les essais qui ont besoin du réseau tout de suite l'attendent (25 s au plus).
    if (kEssaiVisee || kEssaiMeteo || kEssaiWifi || kEssaiCaptures || kControleAuDemarrage)
    {
        for (int i = 0; i < 100 && !wifiDemarre.load(); i++)
        {
            vTaskDelay(pdMS_TO_TICKS(250));
        }

        if (reseau.IsConnected())
        {
            ApresConnexion();
        }
    }

    if (kEssaiVisee)
    {
        DeposerDemande(kDemandeWifi);
    }

    if (kEssaiSon)
    {
        // Les sons, l'un après l'autre. Play() rend la main tout de suite : on
        // attend trois secondes entre deux pour les entendre séparément.
        using companion::audio::Sound;
        for (const Sound son : {Sound::PomodoroDone, Sound::AirAlert})
        {
            sons.Play(son);
            vTaskDelay(pdMS_TO_TICKS(3000));
        }
    }

    if (kEssaiMeteo)
    {
        // Deux appuis simulés sur la tuile Météo : « meteo » puis « sortie ».
        // (La file n'a que quatre places : une seule demande de météo, pour laisser passer les deux panneaux.)
        DeposerDemande(kTuileMeteo);
        // Puis les deux panneaux sans modèle : prévisions, et réglages par-dessus.
        DeposerDemande(kTuilePrevisions);
        DeposerDemande(kTuileReglages);
    }

    if (kEssaiWifi)
    {
        // Compter les réseaux visibles : cela prouve que le P4 et le C6 se parlent et que
        // la radio fonctionne, sans avoir besoin d'aucun mot de passe.
        const int64_t debut = esp_timer_get_time();
        const bool pret = wifiPret.load();
        const int msInit = 0;
        const int nombre = pret ? reseau.ScanCount() : -1;
        printf("WIFI|init=%s|%d ms|reseaux visibles=%d\n", pret ? "ok" : "echec", msInit, nombre);
        LogMemoire();
    }

    // Les demandes déjà dans la file (celle que app_main a déposée au démarrage) sont
    // traitées AVANT la ligne FIN. Dernier paramètre à 0 : ne pas attendre si la file est vide.
    Demande demande;
    while (xQueueReceive(fileDemandes, &demande, 0) == pdTRUE)
    {
        Traiter(*moteur, agent, demande);
    }

    // Combien de pile la tâche a-t-elle utilisé au maximum ? (utile pour régler sa taille)
    ESP_LOGI(TAG, "Pile de la tache LLM : %u octets jamais utilises",
             static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    LogMemoire();
    printf("FIN\n");

    // Le compagnon est prêt : les tuiles apparaissent.
    ecran.ShowTiles(kTuiles, SurTuile);
    if (!capteurPresent)
    {
        // Sans capteur, ces deux tuiles n'ont rien à montrer.
        ecran.SetTileEnabled(kTuileAir, false);
        ecran.SetTileEnabled(kTuileCourbes, false);
    }
    ecran.SetFaceHandler(SurVisage);   // un appui sur le visage : il réagit
    ecran.ShowWifiButton(SurBoutonWifi, kDemandeWifi);
    ecran.ShowClockButton(SurAlarme, kDemandeAlarmeOuvrir);   // un appui sur l'heure : le réveil
    ecran.SetAlarmArmed(alarme.Settings().enabled && alarme.Settings().days != 0);

    // La boucle de la tâche : attendre une demande, la traiter, recommencer. Pour toujours.
    // Pendant l'attente, la tâche DORT : elle ne consomme rien, et le cœur 1 est libre.
    // Le dernier paramètre est la durée maximale d'attente : au bout d'une seconde sans
    // demande, xQueueReceive rend pdFALSE. On en profite pour surveiller le Pomodoro.
    secondesSansDemande = 0;
    while (true)
    {
        if (xQueueReceive(fileDemandes, &demande, pdMS_TO_TICKS(1000)) == pdTRUE)
        {
            // Le visage s'assoupissait : une demande le réveille. (Avant le traitement, pour
            // que l'expression choisie par la réponse ait le dernier mot.)
            if (visageAssoupi)
            {
                visageAssoupi = false;
                ecran.SetFace(Face::Serene);
            }

            Traiter(*moteur, agent, demande);
            secondesSansDemande = 0;
            QuitterVeille();   // toute demande sort de la veille
            continue;
        }

        Surveiller(*moteur, agent);

        // Pendant l'essai des copies d'écran : les faire une fois, quand le réseau a donné
        // l'heure, que le capteur a parlé et que l'historique a de quoi tracer des courbes.
        static bool capturesFaites = false;
        if (kEssaiCaptures && !capturesFaites && horloge.IsSet() && mesureConnue
            && historique.Count() >= kCapturesMesures)
        {
            capturesFaites = true;
            CapturerEcrans(*moteur, agent);
            secondesSansDemande = 0;
        }

        // Pendant l'essai des scènes météo : les montrer et les photographier une fois.
        static bool scenesFaites = false;
        if (kEssaiScenes && !scenesFaites)
        {
            scenesFaites = true;
            CapturerScenes();
            secondesSansDemande = 0;
        }

        // Pendant l'essai du visage : le montrer et le photographier dans tous ses états.
        static bool visagesFaits = false;
        if (kEssaiVisages && !visagesFaits)
        {
            visagesFaits = true;
            CapturerVisages();
            secondesSansDemande = 0;
        }

        // Pendant l'essai du capteur : ouvrir une fois les courbes toutes seules, dès que
        // l'historique a quatre mesures, pour vérifier le panneau sans toucher l'écran.
        static bool courbesEssayees = false;
        if (kEssaiCapteur && !courbesEssayees && historique.Count() >= 4)
        {
            courbesEssayees = true;
            DeposerDemande(kTuileCourbes);
        }

        // La veille : après une minute sans demande, et seulement si rien ne tourne.
        secondesSansDemande++;
        if (pomodoro.Running())
        {
            // Un Pomodoro tourne :
            // on reste (ou on revient) sur l'écran normal, où l'on voit le temps restant.
            secondesSansDemande = 0;
            if (enVeille)
            {
                QuitterVeille();
            }
        }
        else if (messageAffiche)
        {
            // Un message attend d'être lu : l'horloge de veille ne vient pas le recouvrir.
            // L'écran, lui, peut s'atténuer et s'éteindre : le message y sera au réveil.
        }
        else if (SommeilApresSecondes() > 0 && secondesSansDemande >= SommeilApresSecondes())
        {
            if (!enVeille)
            {
                enVeille = true;
                visageAssoupi = false;   // la veille prend le relais : c'est elle qui le réveillera
                // Une autre citation à chaque apparition de l'horloge ; aucune si le réglage est coupé.
                citationVeille = reglages.quotes ? citations.Next() : std::string();
                ecran.SetFace(Face::Sleepy);   // le visage s'endort (visible si l'heure est inconnue)
                ecran.HideCurves();
                ecran.HideForecast();
                FermerReglages();              // garde ce qui a été réglé, puis referme le panneau
            }

            // Écran éteint : l'horloge n'est plus tenue à jour, personne ne la voit.
            if (niveauEcran != NiveauEcran::Eteint)
            {
                AfficherVeille();
            }
            RetenirAspectHorloge();
        }
        else if (!visageAssoupi && SommeilApresSecondes() >= 30
                 && secondesSansDemande == SommeilApresSecondes() - kSecondesAssoupissement)
        {
            // L'horloge de veille arrive dans quelques secondes : les paupières du visage
            // tombent, il s'endort. Une demande d'ici là le réveille.
            ecran.FallAsleep();
            visageAssoupi = true;
        }

        // L'économie d'écran : atténuation, puis extinction, selon les réglages.
        SuivreSommeilEcran();

        // Le bonjour ou le bonsoir, si le détecteur vient de voir quelqu'un arriver.
        Saluer(*moteur, agent);

        // La réserve de citations, renouvelée une fois par jour.
        SuivreCitations();
        SuivreHumeur();

        // Un message à montrer, que les demandes n'auraient pas déjà mis à l'écran.
        SuivreMessages();
        SuivreRappels();

        // Un redémarrage ou un arrêt demandé par la page web.
        SuivreAlimentation();

        // La mémoire de la carte : relevée pour la page web, écrite dans les logs.
        SuivreMemoire();

        // Les pages web ouvertes : leur envoyer ce qui a changé depuis la seconde d'avant.
        serveurWeb.Publish();
    }
}

// ---------------------------------------------------------------------------
// Point d'entrée. ESP-IDF appelle une fonction C nommée "app_main".
// extern "C" empêche le compilateur C++ de modifier ce nom.
// ---------------------------------------------------------------------------
extern "C" void app_main(void)
{
    ESP_LOGI(TAG, "Bonjour depuis l'ESP32-P4 !");

    // Avant un arrêt demandé par la page web, la broche du rétroéclairage est figée, éteinte.
    // On la libère ici, au cas où elle le serait restée : sans cela l'écran resterait noir.
    gpio_hold_dis(BSP_LCD_BACKLIGHT);

    esp_chip_info_t info;
    esp_chip_info(&info);
    ESP_LOGI(TAG, "Puce : %d coeur(s), revision v%d.%d",
             info.cores, info.revision / 100, info.revision % 100);
    LogMemoire();
    ESP_LOGI(TAG, "Strategie du cache de donnees : %u (0 = contournement actif, 2 = defaut ESP-IDF)",
             static_cast<unsigned>(companion_cache_dcache_strategy()));

    // L'écran d'abord : il affiche « Bonjour ! » pendant que le modèle se charge.
    if (!ecran.Start())
    {
        ESP_LOGW(TAG, "Ecran indisponible : les reponses n'apparaitront que dans les logs");
    }
    ecran.ShowCaption("Je me r\xC3\xA9veille...");

    // La mémoire permanente (NVS) : réglages, réseau Wi-Fi, aspect de l'horloge.
    // Si la partition est pleine ou d'une ancienne version, on l'efface et on recommence :
    // c'est la séquence recommandée par ESP-IDF.
    esp_err_t nvs = nvs_flash_init();
    if (nvs == ESP_ERR_NVS_NO_FREE_PAGES || nvs == ESP_ERR_NVS_NEW_VERSION_FOUND)
    {
        nvs_flash_erase();
        nvs = nvs_flash_init();
    }
    if (nvs != ESP_OK)
    {
        ESP_LOGW(TAG, "Memoire permanente indisponible : %s", esp_err_to_name(nvs));
    }
    ChargerAspectHorloge();   // numérique ou analogique : le choix du dernier double appui
    sons.Init();              // le haut-parleur ; sans lui, la carte marche en silence
    ChargerReglages();        // volume, luminosité, délai de veille : les derniers choisis
    ChargerSalutations();     // le jour du dernier bonjour et du dernier bonsoir
    citations.Load();         // les citations gardées du dernier jour connecté
    ChargerMessages();        // les messages reçus et pas encore lus
    ChargerRappels();         // les rappels à heure fixe
    ChargerNomCarte();        // le nom choisi depuis la page web, s'il y en a un
    ChargerAlarme();          // le réveil
    PublierReglagesWeb();     // la page web pourra les lire

    // La file de demandes : kTailleFile éléments de la taille d'une Demande.
    // Elle est créée AVANT la tâche du LLM, qui s'en sert dès son démarrage.
    fileDemandes = xQueueCreate(kTailleFile, sizeof(Demande));
    if (fileDemandes == nullptr)
    {
        ESP_LOGE(TAG, "File de demandes impossible a creer");
        return;
    }

    // Première demande, déposée d'ici : elle attendra dans la file que le modèle soit
    // chargé. La tâche du LLM n'existe même pas encore : c'est tout l'intérêt d'une file.
    DeposerDemande(kDemandeAccueil);

    LogMemoire();

    // Le LLM tourne dans SA tâche, sur le cœur 1 ; l'écran est sur le cœur 0. Paramètres :
    //   fonction, nom, taille de pile en octets, paramètre, priorité, handle, numéro de cœur.
    // 16 Ko de pile : large, car les gros tableaux sont alloués sur le tas, pas sur la pile.
    xTaskCreatePinnedToCore(TacheLlm, "llm", 16 * 1024, nullptr, 5, nullptr, 1);

    // Le Wi-Fi démarre en parallèle, dans une petite tâche qui se supprime une fois la
    // connexion faite (ou abandonnée). Priorité 4, sous celle du LLM ; 8 Ko de pile.
    xTaskCreate(TacheWifi, "wifi", 8 * 1024, nullptr, 4, nullptr);

    // app_main est elle-même une tâche : elle peut se terminer, les autres continuent.
}
