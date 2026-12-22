// ============================================================================
// CompanionScreen.h — L'écran du compagnon
// ============================================================================
// La seule classe du firmware qui touche à l'écran. Le reste du code lui dit
// QUOI afficher ; elle seule sait COMMENT (LVGL, verrou, polices, icônes).
//
// LVGL n'accepte pas d'être appelée par deux tâches à la fois. Chaque méthode
// prend donc le verrou du pilote avant de modifier l'écran, et le rend après.
// Comparaison C# : un lock (...) { ... } autour de chaque accès à l'interface.
//
// Disposition (320 x 480), de haut en bas :
//   1. la barre d'état : la date et l'heure à gauche, le bouton « Wi-Fi » à droite ;
//   2. la carte : le visage, la phrase du compagnon, et une légende en petit ;
//   3. les tuiles : deux rangées de trois, chacune avec une icône et un mot.
// ============================================================================
#pragma once

#include <atomic>   // std::atomic : une variable partagée entre deux tâches sans verrou
#include <cstdint>
#include <span>     // std::span : une vue sur un tableau (≈ ReadOnlySpan<T>)
#include <string>
#include <vector>

#include "WeatherScene.h"

// Déclarations anticipées : on dit au compilateur que ces types existent, sans
// inclure tout LVGL dans les fichiers qui utilisent CompanionScreen.
struct _lv_obj_t;
typedef struct _lv_obj_t lv_obj_t;
struct _lv_event_t;
typedef struct _lv_event_t lv_event_t;
struct _lv_timer_t;
typedef struct _lv_timer_t lv_timer_t;
struct _lv_draw_buf_t;
typedef struct _lv_draw_buf_t lv_draw_buf_t;

namespace companion::ui {

    // Fonction appelée quand on appuie sur une tuile ou un bouton. Elle reçoit un numéro
    // et renvoie true si l'appui a été pris en compte.
    // ATTENTION : elle s'exécute dans la tâche de LVGL, verrou pris. Elle doit rendre la
    // main tout de suite (déposer une demande dans une file) et n'appeler AUCUNE méthode
    // de CompanionScreen.
    using TileHandler = bool (*)(int tileIndex);

    // Les expressions du visage.
    enum class Face
    {
        Serene,     // tout va bien : yeux ronds, léger sourire (expression par défaut)
        Focused,    // concentré : yeux plissés, bouche droite (pendant un Pomodoro)
        Worried,    // inquiet : bouche vers le bas (air chargé, orage)
        Sleepy,     // endormi : yeux fermés (personne n'a rien demandé depuis un moment)
        Joyful,     // joyeux : grand sourire (Pomodoro terminé)
        Thinking,   // réflexion : les yeux vont et viennent pendant que le modèle calcule
        Laughing,   // rire : yeux plissés, très grand sourire (on le chatouille)
        Sulking,    // boude : yeux mi-clos, moue (on l'a trop chatouillé)
        Startled,   // sursaut : yeux écarquillés (on le réveille)
        Yawning,    // bâillement : yeux fermés, bouche ronde (il est tard)
    };

    // L'humeur du visage au repos, d'après la pièce et l'heure. Elle ne change pas
    // l'expression demandée par SetFace : elle y ajoute un petit geste de temps en temps,
    // et seulement quand le visage est serein.
    enum class Mood
    {
        None,     // rien de particulier
        Hot,      // il fait chaud : une goutte de sueur perle à sa tempe
        Cold,     // il fait froid : il frissonne
        Tired,    // il est tard : il bâille
        Stuffy,   // l'air est chargé : il a l'air gêné par moments
    };

    // Un décor posé sur le visage pour un jour particulier.
    enum class FaceDecor
    {
        None,
        WinterHat,    // un bonnet à pompon
        Sunglasses,   // des lunettes de soleil
        Confetti,     // des confettis qui tombent
    };

    // Ce qui arrive au visage quand on le touche. L'écran réagit tout seul (expression,
    // animation) ; il prévient ensuite le programme, qui peut y ajouter un son.
    enum class FaceTouch
    {
        Tickle,   // un appui : il sourit
        Laugh,    // plusieurs appuis rapprochés : il rit
        Sulk,     // on insiste : il boude quelques secondes, et n'écoute plus
        Wake,     // il dormait : il sursaute et se réveille
    };

    // La fonction appelée quand on touche le visage. Elle s'exécute dans la tâche de
    // l'écran, verrou pris : elle doit être brève et n'appeler aucune méthode de l'écran.
    using FaceHandler = void (*)(FaceTouch touch);

    // Les icônes des tuiles (dessinées par tools\gen_icons.py, rangées dans Icons.h).
    enum class Icon
    {
        Air,
        Cloud,
        Timer,
        Pomodoro,
        Note,
        Bars,
        Chart,
        Sun,
        Sliders,
    };

    // Ce qu'il faut pour créer une tuile : son icône et son mot.
    struct TileSpec
    {
        Icon icon;
        const char* label;
    };

    class CompanionScreen
    {
    public:
        // Nombre maximal de tuiles : deux rangées de trois.
        static constexpr int kMaxTiles = 6;

        // Démarre l'écran, charge les polices et crée la barre d'état et la carte.
        // Renvoie false (et écrit un log) si l'écran ou une police ne démarre pas.
        bool Start();

        // ---- La carte ----

        // Affiche la phrase du compagnon. Elle apparaît en fondu.
        //   keepScene : false (le cas général) retire la scène météo, et le visage revient ;
        //               true la laisse en place (la phrase est une réponse de météo).
        void ShowPhrase(const std::string& text, bool keepScene = false);

        // Affiche le début d'une phrase pendant que le modèle l'écrit : tout de suite, sans
        // fondu, sans toucher au visage ni à la scène. ShowPhrase viendra poser la phrase
        // définitive (sans fondu non plus : elle est déjà sous les yeux).
        void ShowPhraseDraft(const std::string& text);

        // Remplace le visage par la scène météo animée (ciel, soleil ou lune, nuages, pluie...).
        // Elle reste jusqu'à la prochaine phrase affichée sans « keepScene ». Pendant un calcul
        // le visage qui réfléchit reprend sa place, puis la scène revient. Elle se met en
        // pause toute seule quand un panneau, l'horloge de veille ou la veille de l'écran la cache.
        void ShowWeatherScene(const WeatherSceneSpec& spec);

        // Affiche la légende : la petite ligne grise sous la phrase (« Météo · Paris · il y a
        // 2 min »). Pendant un calcul elle est remplacée par « Je réfléchis... », puis revient.
        void ShowCaption(const std::string& text);

        // Change l'expression du visage. Pendant un calcul, elle est retenue et dessinée après.
        void SetFace(Face face);

        // Le visage s'endort : ses paupières tombent en deux secondes, puis il dort
        // (expression Sleepy). Sans effet s'il dort déjà.
        void FallAsleep();

        // La fonction à prévenir quand on touche le visage (nullptr : personne).
        void SetFaceHandler(FaceHandler handler);

        // L'humeur du visage au repos, et le décor du jour. Sans effet visible tant que le
        // visage n'est pas à l'écran.
        void SetMood(Mood mood);

        // Une petite fête de quelques secondes : le visage rit, tressaute, et des confettis
        // tombent. Sans effet si le visage n'est pas à l'écran.
        void Celebrate();
        void SetFaceDecor(FaceDecor decor);

        // ---- La barre d'état ----

        // Affiche la date et l'heure, à gauche (« Lun 7 Déc · 14:32 »). Texte vide : rien.
        void ShowClock(const std::string& text);

        // Affiche le bouton « Wi-Fi », à droite. Un appui appelle handler(index).
        void ShowWifiButton(TileHandler handler, int index);

        // Colore l'icône du Wi-Fi : verte si la carte est connectée, grise sinon.
        void SetWifiConnected(bool connected);

        // ---- Les tuiles ----

        // Crée les tuiles (une seule fois). Un appui appelle handler(numéro de la tuile).
        void ShowTiles(std::span<const TileSpec> tiles, TileHandler handler);

        // Change le mot d'une tuile (« Wi-Fi » → « Connecté », par exemple).
        void SetTileLabel(int tileIndex, const std::string& text);

        // Passe une tuile en mode « en cours » : fond coloré, un texte en gros à la place de
        // l'icône (le temps restant, « 18:42 ») et une barre de progression.
        //   percent : part du temps ÉCOULÉ, de 0 à 100.
        void SetTileProgress(int tileIndex, const std::string& text, int percent);

        // Remet une tuile dans son état normal (icône et mot).
        void ClearTileProgress(int tileIndex);

        // Met une tuile hors service (false) ou la remet en service (true). Hors service,
        // elle reste à sa place mais pâlit et ne répond plus au doigt : c'est la manière de
        // dire qu'il lui manque quelque chose (un capteur qui n'est pas branché).
        void SetTileEnabled(int tileIndex, bool enabled);

        // Désigne la tuile « active » : celle dont la réponse est à l'écran. Son icône prend
        // une autre couleur. Une seule tuile à la fois ; un numéro hors plage (-1) : aucune.
        void SetSelectedTile(int tileIndex);

        // true : le compagnon calcule ; les tuiles sont grisées et ne répondent plus, le
        // visage passe en « réflexion » et la légende dit « Je réfléchis... ».
        // false : tout revient à l'état d'avant.
        // (Un appui sur une tuile passe tout seul en « occupé » : il reste à appeler
        // SetBusy(false) une fois la réponse affichée.)
        void SetBusy(bool busy);

        // Nombre d'images de l'animation des yeux dessinées depuis le démarrage. Deux lectures
        // espacées d'une durée connue donnent le nombre d'images par seconde : c'est la mesure
        // de la fluidité de l'écran (étape 8 du module 3 bis).
        // "static" : la méthode ne dépend d'aucun objet, on l'appelle par CompanionScreen::AnimationFrames().
        static uint32_t AnimationFrames();

        // ---- L'écran de visée (Wi-Fi par code QR) ----

        // Affiche l'image de la caméra en plein écran, pour viser un code QR.
        //   gray : l'image en niveaux de gris (un octet par point), de width x height points.
        //          Seul le carré central de 320 x 320 est montré. L'image est recopiée :
        //          le tampon peut être réutilisé aussitôt.
        //   text : la ligne écrite sous l'image.
        // Le premier appel fait apparaître l'écran de visée ; les suivants changent l'image.
        // Deux boutons en bas : « Annuler » appelle handler(cancelIndex), « Oublier »
        // (oublier le réseau enregistré) appelle handler(forgetIndex). Tâche LVGL.
        void ShowViewfinder(const uint8_t* gray, int width, int height, const std::string& text,
                            TileHandler handler, int cancelIndex, int forgetIndex);

        // Change seulement le texte de l'écran de visée (l'image reste figée).
        void SetViewfinderText(const std::string& text);

        // Referme l'écran de visée : la carte et les tuiles réapparaissent.
        void HideViewfinder();

        // ---- L'horloge de veille ----

        // Recouvre tout l'écran d'une horloge. En haut, la date à gauche et l'ambiance de la
        // pièce à droite (température et humidité, chacune derrière son icône ; deux chaînes
        // vides cachent l'ensemble). Sous l'horloge, une citation, s'il y en a une : sans
        // citation, l'horloge se place au milieu de l'écran. La citation est cachée tant que
        // l'écran est atténué : à si peu de lumière, un texte fin ne se lit pas.
        // Le premier appel fait apparaître l'horloge ; les suivants changent les textes et
        // remettent les aiguilles à l'heure.
        //
        // Deux aspects : NUMÉRIQUE (l'heure en très gros) ou ANALOGIQUE (un cadran, trois
        // aiguilles dont une trotteuse, que l'écran fait avancer seul chaque seconde).
        //   - UN appui referme l'horloge et appelle handler(index) (tâche LVGL) ;
        //   - DEUX appuis rapprochés passent d'un aspect à l'autre, sans la refermer.
        // Pour distinguer les deux, l'écran attend un tiers de seconde après un appui.
        //   secondsOfDay : secondes écoulées depuis minuit, heure locale (pour les aiguilles).
        void ShowIdleClock(const std::string& time, const std::string& date, const std::string& temperature,
                           const std::string& humidity, const std::string& quote, int secondsOfDay,
                           TileHandler handler, int index);

        // true si la citation peut s'afficher sous l'horloge : tous ses caractères sont dans
        // la police, et le texte, mis en lignes, tient sous le cadran de l'horloge analogique
        // (l'aspect qui laisse le moins de place). La mesure se fait avec la vraie police :
        // un « m » prend plus de place qu'un « i », compter les caractères ne suffirait pas.
        bool QuoteFits(const std::string& quote);

        // L'aspect de l'horloge : true = analogique. Le double appui le change ; le
        // programme principal le lit pour s'en souvenir d'un démarrage à l'autre.
        bool IdleClockAnalog() const { return idleAnalog_; }
        void SetIdleClockAnalog(bool analog);

        // Referme l'horloge de veille (sans effet si elle n'est pas affichée).
        void HideIdleClock();

        // ---- Les courbes ----

        // Une courbe : son titre (« Température · 24° (de 21° à 25°) ») et ses valeurs, de la
        // plus ancienne à la plus récente. kNoValue marque une mesure absente (un trou).
        struct Curve
        {
            std::string caption;
            std::span<const int32_t> values;
        };
        static constexpr int32_t kNoValue = INT32_MAX;
        static constexpr int kCurves = 4;

        // Recouvre tout l'écran de quatre courbes empilées, chacune à son échelle (du plus
        // petit au plus grand de ses points). Les valeurs sont recopiées. Toucher l'écran
        // referme le panneau et appelle handler(index) (tâche LVGL).
        //   title    : le titre du panneau ;
        //   footnote : la ligne du bas (la durée couverte).
        void ShowCurves(const std::string& title, std::span<const Curve, kCurves> curves,
                        const std::string& footnote, TileHandler handler, int index);

        // Referme le panneau des courbes (sans effet s'il n'est pas affiché).
        void HideCurves();

        // ---- Les prévisions ----

        // Une ligne du tableau des jours : une icône pour le temps, « Demain », la température
        // la plus basse, une barre qui montre l'écart, la plus haute, et le risque de pluie.
        struct ForecastRow
        {
            std::string day;        // « Aujourd'hui », « Demain », « Ven » ; vide = ligne vide
            std::string kind;       // l'un des six mots de météo : il choisit l'icône
            int low = 0;            // température minimale, en degrés
            int high = 0;           // température maximale, en degrés
            int rainPercent = 0;    // risque de pluie, de 0 à 100
        };

        // La ligne du baromètre, sous le tableau des jours.
        struct ForecastBarometer
        {
            std::string pressure;   // « 1012 hPa » ; vide = pas de ligne (pas de capteur)
            std::string trend;      // « forte baisse », « stable »… ; vide = tendance inconnue
            int direction = 0;      // -1 la pression baisse, 0 stable ou inconnue, +1 elle monte
        };

        static constexpr int kForecastRows = 3;    // aujourd'hui, demain, après-demain
        static constexpr int kForecastTicks = 4;   // heures écrites sous les graphiques

        // Recouvre tout l'écran du panneau des prévisions. De haut en bas : un en-tête (le
        // titre, le lieu, un bouton pour fermer), une carte pour les prochaines heures (la
        // température en courbe, le risque de pluie en barres), une carte d'une ligne par
        // jour, la ligne du baromètre, puis le commentaire du modèle.
        // Toucher le bouton, ou l'écran ailleurs, le referme et appelle handler(index)
        // (tâche LVGL).
        //   city         : le lieu, écrit à côté du titre ; vide = rien ;
        //   temperatures : une valeur par heure (l'unité importe peu : l'échelle s'adapte) ;
        //   rain         : une valeur par heure, de 0 à 100 ;
        //   hours        : les heures à écrire sous les graphiques, de gauche à droite ;
        //   footnote     : le texte du bas, sur trois lignes au plus (le commentaire du modèle).
        void ShowForecast(const std::string& city, const std::string& temperatureCaption,
                          std::span<const int32_t> temperatures, const std::string& rainCaption,
                          std::span<const int32_t> rain, std::span<const std::string, kForecastTicks> hours,
                          std::span<const ForecastRow, kForecastRows> rows, const ForecastBarometer& barometer,
                          const std::string& footnote, TileHandler handler, int index);

        // Referme le panneau des prévisions (sans effet s'il n'est pas affiché).
        void HideForecast();

        // ---- Les réglages ----

        // Ce que l'on peut régler depuis l'écran.
        struct Settings
        {
            int volume = 60;        // le son, de 0 (muet) à 100
            int brightness = 80;    // la luminosité de l'écran, de 10 à 100
            int idleSeconds = 60;   // délai avant l'horloge de veille ; 0 = jamais
            bool autoStandby = true;   // la veille automatique de l'écran (atténuation, puis extinction)
            int offSeconds = 15 * 60;  // délai avant l'extinction de l'écran ; 0 = jamais (il reste atténué)
            bool wakeOnMotion = true;  // le détecteur de mouvement rallume l'écran et le garde allumé
            bool quotes = true;        // une citation sous l'horloge de veille
            bool greetings = true;     // la carte dit bonjour le matin et bonsoir le soir
            bool flipped = false;      // l'écran est retourné de 180 degrés (carte posée tête en bas)
        };

        // ---- Le réveil ----
        // Le réglage du réveil, tel que l'écran le montre.
        struct Alarm
        {
            bool enabled = false;
            int hour = 7;              // 0 à 23
            int minute = 0;            // 0 à 59
            uint8_t days = 0b0011111;  // un bit par jour coché : bit 0 = lundi … bit 6 = dimanche
        };

        // Rend l'heure de la barre d'état sensible au toucher : handler(index) est appelée
        // à chaque appui (c'est l'entrée du réglage du réveil). À appeler une seule fois.
        void ShowClockButton(TileHandler handler, int index);

        // Montre ou cache la petite cloche à droite de l'heure : « le réveil est activé ».
        void SetAlarmArmed(bool armed);

        // Recouvre l'écran du panneau du réveil : l'heure avec ses boutons + et −, un
        // interrupteur, les sept jours. handler(changeIndex) est appelée à chaque
        // changement (la valeur se lit alors avec CurrentAlarm), handler(closeIndex)
        // quand on referme. Appelée panneau déjà ouvert, elle le met à jour.
        void ShowAlarm(const Alarm& alarm, TileHandler handler, int changeIndex, int closeIndex);

        // Le réglage tel que le panneau le montre en ce moment.
        Alarm CurrentAlarm() const;

        // La phrase sous le panneau du réveil (« Prochaine sonnerie : demain à 07:00 »).
        void SetAlarmHint(const std::string& text);

        // Referme le panneau du réveil (sans effet s'il n'est pas affiché).
        void HideAlarm();

        // true tant que le panneau du réveil est à l'écran.
        bool AlarmShown() const;

        // Le réveil sonne : un écran qui passe devant tout le reste, avec l'heure en grand
        // et deux boutons. handler(stopIndex) pour « Arrêter », handler(snoozeIndex) pour
        // « Reporter de 10 minutes ». L'écran ne se referme pas tout seul : HideRinging.
        void ShowRinging(const std::string& time, const std::string& date, TileHandler handler, int stopIndex,
                         int snoozeIndex);
        void HideRinging();

        // ---- Les messages ----

        // Ce que montre l'écran d'un message.
        struct MessageView
        {
            // La pastille d'une ANNONCE envoyée par un programme. None : ce n'est pas une
            // annonce mais un MOT écrit à la main, montré dans une bulle au-dessus du visage.
            enum class Badge { None, Ok, Error, Info };

            // Un trait d'un DESSIN : sa couleur (0 à 5, voir kDrawingColors) et ses points,
            // dans un carré gradué de 0 à 255 (x vers la droite, y vers le bas). Un trait
            // d'un seul point est un point posé.
            struct Point
            {
                uint8_t x = 0;
                uint8_t y = 0;
                bool operator==(const Point&) const = default;
            };
            struct Stroke
            {
                int color = 0;
                std::vector<Point> points;
                bool operator==(const Stroke&) const = default;
            };

            std::string header;   // « Message », « Message 1 / 3 », « Annonce », « Dessin »
            std::string time;     // l'heure d'arrivée, en haut à droite (peut être vide)
            std::string text;     // le message ; pour un dessin, sa légende (peut être vide)
            std::string detail;   // une ligne de précision sous une annonce (peut être vide)
            Badge badge = Badge::None;

            // Non vide : c'est un dessin. L'écran le rejoue trait par trait, dans l'ordre
            // où il a été tracé, en deux à trois secondes.
            std::vector<Stroke> strokes;
        };

        // Recouvre l'écran d'un message et d'un bouton « Vu ». Rappelée, elle change le
        // message montré. Le bouton appelle onSeen(index) (tâche LVGL) ; l'écran ne se
        // referme pas seul : c'est à l'appelant de montrer le message suivant ou d'appeler
        // HideMessage.
        void ShowMessage(const MessageView& view, TileHandler onSeen, int index);
        void HideMessage();

        // Le texte tel que l'écran saura l'écrire : les caractères absents de la police
        // (émoticônes, autres alphabets) et les retours à la ligne sont retirés, les espaces
        // en trop aussi. Fonction pure : elle peut être appelée depuis n'importe quelle tâche.
        static std::string Printable(const std::string& text);

        // Fonction appelée avec une valeur (tâche LVGL : rester bref, ne pas rappeler l'écran).
        using ValueHandler = void (*)(int value);

        // Comment joindre la page web de la carte : ce que montrent la ligne « Page web »
        // des réglages et le panneau du code QR. Deux cas :
        //   - la carte est sur le Wi-Fi de la maison : le code est l'adresse de la page ;
        //   - la carte a créé son propre réseau : le code est celui de CE réseau (nom et
        //     mot de passe), que le téléphone rejoint en le scannant.
        struct WebAccess
        {
            std::string address;   // écrit sur la ligne des réglages (« 192.168.1.57 ») ; vide =
                                   // pas de page : la ligne dit « Sans Wi-Fi » et ne répond pas
            std::string title;     // en grand sous le code ; vide = l'adresse
            std::string detail;    // en petit dessous (« ou compagnon-3fa2.local ») ; vide = rien
            std::string qrText;    // le contenu du code ; vide = « http://adresse/ »
            std::string hint;      // le mode d'emploi sous la carte ; vide = celui du Wi-Fi de la maison
        };

        // Recouvre tout l'écran du panneau des réglages : une liste de six lignes, chacune
        // avec son icône (≈ les réglages d'un téléphone).
        //   - Volume et Luminosité : un curseur ;
        //   - Horloge de veille et Écran éteint après : un bouton qui montre la durée
        //     choisie ; le toucher passe à la durée suivante ;
        //   - Veille automatique : un interrupteur ;
        //   - Page web : l'adresse de la page que sert la carte ; le toucher ouvre un
        //     panneau qui montre un code QR à scanner avec un téléphone (voir WebAccess).
        // La croix, en haut à droite, referme le panneau.
        //   - la luminosité s'applique à l'écran pendant que le doigt glisse ;
        //   - onVolume(volume) est appelée quand le doigt lâche le curseur du volume (pour
        //     faire entendre le nouveau réglage) ;
        //   - la croix referme le panneau et appelle onClose(index).
        // Les valeurs choisies se lisent avec CurrentSettings().
        void ShowSettings(const Settings& settings, ValueHandler onVolume, TileHandler onClose, int index,
                          const WebAccess& web = {});

        // Les réglages tels que l'écran les montre en ce moment.
        Settings CurrentSettings() const;

        // Le texte de la ligne « Batterie » des réglages : « 82 %, en charge », « Aucune »…
        // Vide : la carte ne sait pas (puce d'énergie muette). Peut être appelée à tout moment.
        void SetPowerText(const std::string& text);

        // Referme le panneau des réglages (sans effet s'il n'est pas affiché).
        void HideSettings();

        // Règle la luminosité de l'écran, de 10 à 100 (au démarrage, avec la valeur gardée).
        void SetBrightness(int percent);

        // Retourne l'écran de 180 degrés (true) ou le remet dans le sens d'origine (false) :
        // l'image, le tactile et l'image de la caméra dans l'écran de visée. Tout l'écran
        // est redessiné aussitôt. Sans effet si le sens demandé est déjà le bon.
        void SetFlipped(bool flipped);

        // ---- L'économie d'écran ----
        //
        // Le rétroéclairage est ce qui consomme le plus sur un écran : on le baisse quand
        // personne ne regarde. Deux niveaux :
        //   - off = false : écran ATTÉNUÉ, ce qui est affiché reste lisible dans la pénombre ;
        //   - off = true  : écran ÉTEINT, tout noir.
        // Dans les deux cas un voile invisible recouvre l'écran et capte le doigt : le
        // premier toucher ne fait que rallumer (il n'atteint ni tuile ni bouton), puis
        // appelle onWake(index) (tâche LVGL : rester bref).
        // On peut appeler EnterStandby une seconde fois pour passer d'un niveau à l'autre.
        void EnterStandby(bool off, TileHandler onWake, int index);

        // Rallume l'écran à la luminosité réglée et retire le voile (sans effet sinon).
        void LeaveStandby();

        // L'écran est-il atténué ou éteint ? Redevient false dès qu'un doigt l'a rallumé.
        bool InStandby() const { return standby_; }

        // ---- Copie d'écran (outil de mise au point) ----
        // Photographie ce que l'écran montre et l'écrit dans les logs, pour que le PC en
        // fasse une image (tools\captures_ecran.py). « name » nomme l'image.
        // Retour : false si la mémoire a manqué. Lent (plusieurs secondes de port série) :
        // à n'appeler que depuis un essai, jamais en fonctionnement normal.
        bool WriteScreenshot(const char* name);

    private:
        // ---- La barre d'état ----
        lv_obj_t* clockLabel_ = nullptr;
        lv_obj_t* wifiButton_ = nullptr;
        lv_obj_t* wifiIcon_ = nullptr;
        TileHandler wifiHandler_ = nullptr;
        int wifiIndex_ = 0;
        static void OnWifiClicked(lv_event_t* event);
        lv_obj_t* alarmBell_ = nullptr;         // la cloche à droite de l'heure
        TileHandler clockHandler_ = nullptr;
        int clockIndex_ = 0;
        static void OnClockClicked(lv_event_t* event);

        // ---- Le panneau du réveil ----
        lv_obj_t* alarm_ = nullptr;             // le panneau
        lv_obj_t* alarmHour_ = nullptr;         // les deux chiffres de l'heure
        lv_obj_t* alarmMinute_ = nullptr;       // ceux des minutes
        lv_obj_t* alarmSwitch_ = nullptr;       // l'interrupteur « Réveil activé »
        lv_obj_t* alarmDays_[7] = {};           // les pastilles des jours, lundi en premier
        lv_obj_t* alarmDayLetters_[7] = {};     // leurs lettres
        lv_obj_t* alarmHint_ = nullptr;         // la phrase du bas
        // Les valeurs en cours : écrites par la tâche de LVGL, lues par celle du LLM.
        std::atomic<bool> alarmEnabled_{false};
        std::atomic<int> alarmHourValue_{7};
        std::atomic<int> alarmMinuteValue_{0};
        std::atomic<int> alarmDaysValue_{0b0011111};
        TileHandler alarmHandler_ = nullptr;
        int alarmChangeIndex_ = 0;
        int alarmCloseIndex_ = 0;
        static void OnAlarmStepClicked(lv_event_t* event);
        static void OnAlarmSwitchChanged(lv_event_t* event);
        static void OnAlarmDayClicked(lv_event_t* event);
        static void OnAlarmCloseClicked(lv_event_t* event);
        void CreateAlarm();
        void RefreshAlarm();                    // remet les chiffres, l'interrupteur et les jours en accord avec les valeurs

        // ---- L'écran de sonnerie ----
        lv_obj_t* ringing_ = nullptr;           // l'écran
        lv_obj_t* ringingTime_ = nullptr;
        lv_obj_t* ringingDate_ = nullptr;
        TileHandler ringingHandler_ = nullptr;
        int ringingStopIndex_ = 0;
        int ringingSnoozeIndex_ = 0;
        static void OnRingingStopClicked(lv_event_t* event);
        static void OnRingingSnoozeClicked(lv_event_t* event);
        void CreateRinging();

        // ---- Les messages ----
        lv_obj_t* message_ = nullptr;           // le panneau
        lv_obj_t* messageHeader_ = nullptr;
        lv_obj_t* messageTime_ = nullptr;
        lv_obj_t* messageBubble_ = nullptr;     // un mot : la bulle, son texte, sa pointe, le visage
        lv_obj_t* messageBubbleText_ = nullptr;
        lv_obj_t* messageTail_ = nullptr;
        lv_obj_t* messageEyes_[2] = {};
        lv_obj_t* messageSmile_ = nullptr;
        lv_obj_t* messageCard_ = nullptr;       // une annonce : la carte, sa pastille, ses deux textes
        lv_obj_t* messageBadge_ = nullptr;
        lv_obj_t* messageBadgeIcon_ = nullptr;
        lv_obj_t* messageTitle_ = nullptr;
        lv_obj_t* messageDetail_ = nullptr;
        TileHandler messageHandler_ = nullptr;
        int messageIndex_ = 0;

        // Un dessin : sa carte, la surface où LVGL trace (un « canevas ») et la mémoire de
        // cette surface, sa légende. Créés au premier dessin reçu.
        lv_obj_t* messageDrawCard_ = nullptr;
        lv_obj_t* messageCanvas_ = nullptr;
        lv_draw_buf_t* messageDrawBuffer_ = nullptr;
        lv_obj_t* messageLegend_ = nullptr;
        std::vector<MessageView::Stroke> drawingStrokes_;   // le dessin en cours d'affichage
        size_t drawingStroke_ = 0;              // le trait en cours de tracé…
        size_t drawingPoint_ = 0;               // … et le point d'où part son prochain segment
        int drawingStep_ = 1;                   // segments tracés à chaque battement
        lv_timer_t* drawingTimer_ = nullptr;    // bat pendant que le dessin se trace
        static void OnDrawingTimer(lv_timer_t* timer);
        void CreateDrawing();
        void StartDrawing(const std::vector<MessageView::Stroke>& strokes);
        void StopDrawing();
        void DrawNextSegments();
        static void OnMessageSeenClicked(lv_event_t* event);
        void CreateMessage();

        // ---- La carte ----
        lv_obj_t* phraseLabel_ = nullptr;
        lv_obj_t* captionLabel_ = nullptr;
        std::string caption_;        // la légende demandée par ShowCaption (cachée pendant un calcul)

        // Le visage : deux yeux, et une bouche qui est soit une courbe (arc), soit un trait.
        lv_obj_t* eyeLeft_ = nullptr;
        lv_obj_t* eyeRight_ = nullptr;
        lv_obj_t* mouthArc_ = nullptr;
        lv_obj_t* mouthLine_ = nullptr;
        Face face_ = Face::Serene;   // l'expression demandée par SetFace
        bool busy_ = false;          // true pendant un calcul : le visage montre Thinking

        // La vie du visage : il cligne des yeux et regarde ailleurs de temps en temps, il
        // réagit quand on le touche, et de petits « z » flottent quand il dort.
        lv_obj_t* faceTouch_ = nullptr;        // la zone sensible, invisible, posée sur le visage
        lv_obj_t* sleepMarks_[2] = {};         // les « z » du sommeil
        bool sleepMarksOn_ = false;
        lv_timer_t* faceTimer_ = nullptr;      // bat quatre fois par seconde
        FaceHandler faceHandler_ = nullptr;
        int eyeWidth_ = 26;                    // les yeux de l'expression dessinée : les
        int eyeHeight_ = 26;                   // animations partent de là et y reviennent
        int eyeY_ = 0;
        bool reacting_ = false;                // true : une réaction passe avant face_
        Face reaction_ = Face::Serene;
        int reactionMs_ = 0;                   // temps que la réaction doit encore durer
        bool sulking_ = false;                 // true : il boude, les appuis sont ignorés
        int taps_ = 0;                         // appuis rapprochés déjà comptés
        int tapWindowMs_ = 0;                  // temps avant d'oublier ces appuis
        int idleMs_ = 3000;                    // temps avant le prochain clignement
        Face ShownFace() const;                // l'expression à dessiner à cet instant
        bool Covered() const;                  // true : un panneau recouvre la carte
        bool FaceVisible() const;              // true : le visage est à l'écran
        void React(Face face, int milliseconds);
        void TickFace(int milliseconds);
        void Blink();
        void Glance();
        void Bounce();
        void ShowSleepMarks(bool on);
        static void OnFaceTimer(lv_timer_t* timer);
        static void OnFaceClicked(lv_event_t* event);
        static void AnimateBlink(void* self, int32_t percent);
        static void AnimateDroop(void* self, int32_t percent);
        static void AnimateGlance(void* self, int32_t offset);
        static void AnimateBounce(void* self, int32_t offset);

        // L'humeur et le décor : les objets sont créés avec le visage et cachés ; c'est
        // UpdateFaceExtras qui montre ceux du moment et lance ou arrête leurs animations.
        static constexpr int kConfettiCount = 14;
        Mood mood_ = Mood::None;
        FaceDecor decor_ = FaceDecor::None;
        int moodMs_ = 4000;                    // temps avant le prochain geste d'humeur
        int celebrateMs_ = 0;                  // temps de fête restant (confettis)
        lv_obj_t* sweat_ = nullptr;            // la goutte de sueur
        bool sweatOn_ = false;
        lv_obj_t* hatParts_[3] = {};           // le bonnet : la calotte, le bord, le pompon
        lv_obj_t* glasses_[3] = {};            // les lunettes : deux verres et le pont
        lv_obj_t* confetti_[kConfettiCount] = {};
        bool confettiOn_ = false;
        void CreateFaceExtras(lv_obj_t* parent);
        void UpdateFaceExtras();
        bool drafting_ = false;   // la phrase à l'écran est un brouillon en cours d'écriture
        int FaceShift() const;   // de combien le visage descend pour faire place au décor
        void Shiver();

        // La scène météo, qui prend la place du visage pour une réponse de météo.
        WeatherScene scene_;
        bool sceneWanted_ = false;   // true : la phrase affichée est une réponse de météo
        WeatherSceneSpec sceneSpec_; // la scène demandée par ShowWeatherScene
        void UpdateScene();          // montre la scène ou le visage, selon l'état du moment
        void PlacePhrase();          // centre la phrase sous le visage ou sous la scène

        void CreateStatusBar(lv_obj_t* screen);
        void CreateCard(lv_obj_t* screen);
        void CreateFace(lv_obj_t* parent);
        void ApplyFace(Face face);

        // ---- Les tuiles ----
        // Une tuile est un bouton qui contient cinq objets ; selon son mode, on en montre
        // certains et on cache les autres.
        struct TileSlot
        {
            CompanionScreen* screen = nullptr;
            int index = 0;
            lv_obj_t* button = nullptr;
            lv_obj_t* icon = nullptr;       // mode normal : l'icône
            lv_obj_t* label = nullptr;      // le mot, dans les deux modes
            lv_obj_t* bigText = nullptr;    // mode « en cours » : le temps restant, en gros
            lv_obj_t* barBack = nullptr;    // mode « en cours » : le fond de la barre
            lv_obj_t* barFill = nullptr;    //                     et sa partie remplie
            bool inProgress = false;
            bool disabled = false;          // hors service : pâle, sourde au toucher
        };
        TileSlot tiles_[kMaxTiles];
        int tileCount_ = 0;
        int selectedTile_ = -1;      // la tuile active (-1 : aucune)
        TileHandler tileHandler_ = nullptr;

        // "static" : une fonction de classe sans objet, seule forme que LVGL sait appeler.
        static void OnTileClicked(lv_event_t* event);

        // Les deux méthodes suivantes supposent le verrou DÉJÀ pris par l'appelant.
        void ApplyBusy(bool busy);
        void StyleTile(TileSlot& slot);   // couleurs et objets visibles selon le mode et busy_

        // ---- L'écran de visée ----
        // Un panneau qui recouvre tout, créé au premier usage puis caché ou montré.
        lv_obj_t* viewfinder_ = nullptr;        // le panneau
        lv_obj_t* viewfinderImage_ = nullptr;   // l'image de la caméra
        lv_obj_t* viewfinderLabel_ = nullptr;   // le texte sous l'image
        uint16_t* viewfinderPixels_ = nullptr;  // les points affichés (320 x 320, en PSRAM)
        TileHandler cancelHandler_ = nullptr;
        int cancelIndex_ = 0;
        int forgetIndex_ = 0;
        static void OnCancelClicked(lv_event_t* event);
        static void OnForgetClicked(lv_event_t* event);
        void CreateViewfinder();

        // ---- L'horloge de veille ----
        lv_obj_t* idleClock_ = nullptr;         // le panneau
        lv_obj_t* idleTime_ = nullptr;
        lv_obj_t* idleDate_ = nullptr;
        lv_obj_t* idleAmbiance_ = nullptr;      // en haut à droite : les deux icônes et leurs valeurs
        lv_obj_t* idleIcons_[2] = {};           // le thermomètre, la goutte
        lv_obj_t* idleTemperature_ = nullptr;
        lv_obj_t* idleHumidity_ = nullptr;
        lv_obj_t* idleQuote_ = nullptr;         // la citation, sous l'horloge
        bool idleHasQuote_ = false;             // il y a une citation à montrer
        bool idleVivid_ = false;                // couleurs vives (écran atténué) : la citation est cachée
        TileHandler idleHandler_ = nullptr;
        int idleIndex_ = 0;
        static void OnIdleClockClicked(lv_event_t* event);
        void CreateIdleClock();

        // L'horloge analogique.
        std::atomic<bool> idleAnalog_{false};   // l'aspect choisi (lu aussi par la tâche du LLM)
        lv_obj_t* idleDialBox_ = nullptr;       // la boîte qui porte le cadran, les repères et les aiguilles
        lv_obj_t* idleDial_ = nullptr;          // le cadran : un disque
        lv_obj_t* idleMarks_[12] = {};          // les douze repères des heures
        lv_obj_t* idleHands_[3] = {};           // les aiguilles : heures, minutes, secondes
        lv_obj_t* idleHub_ = nullptr;           // le petit disque au centre
        int idleBaseSeconds_ = 0;               // l'heure donnée au dernier ShowIdleClock (secondes depuis minuit)
        uint32_t idleBaseTick_ = 0;             // ... et l'instant où elle a été donnée (horloge de LVGL)
        int idleShownSecond_ = -1;              // la seconde que montrent les aiguilles
        lv_timer_t* idleHandsTimer_ = nullptr;  // fait avancer les aiguilles
        lv_timer_t* idleTapTimer_ = nullptr;    // attend un éventuel second appui
        static void OnIdleHandsTimer(lv_timer_t* timer);
        static void OnIdleTapTimeout(lv_timer_t* timer);
        void ApplyIdleMode();                   // montre le bon aspect
        void ApplyIdlePalette(bool vivid);      // couleurs normales, ou vives pour l'écran atténué
        void MoveHands();                       // place les trois aiguilles

        // ---- Les courbes ----
        lv_obj_t* curves_ = nullptr;            // le panneau
        lv_obj_t* curvesTitle_ = nullptr;
        lv_obj_t* curvesFootnote_ = nullptr;
        lv_obj_t* curveCaptions_[kCurves] = {};
        lv_obj_t* curveCharts_[kCurves] = {};
        void* curveSeries_[kCurves] = {};       // les séries de LVGL (lv_chart_series_t*), type masqué ici
        TileHandler curvesHandler_ = nullptr;
        int curvesIndex_ = 0;
        static void OnCurvesClicked(lv_event_t* event);
        void CreateCurves();

        // ---- Les prévisions ----
        lv_obj_t* forecast_ = nullptr;          // le panneau
        lv_obj_t* forecastCity_ = nullptr;      // le lieu, à côté du titre
        lv_obj_t* forecastFootnote_ = nullptr;
        lv_obj_t* forecastCaptions_[2] = {};    // température, pluie
        lv_obj_t* forecastCharts_[2] = {};
        void* forecastSeries_[2] = {};          // lv_chart_series_t*
        lv_obj_t* forecastHours_[kForecastTicks] = {};
        // Une ligne par jour : l'icône du temps, le nom du jour, la température la plus
        // basse, la barre de l'écart (son fond et sa partie colorée), la plus haute, la pluie.
        lv_obj_t* forecastIcons_[kForecastRows] = {};
        lv_obj_t* forecastDays_[kForecastRows] = {};
        lv_obj_t* forecastLows_[kForecastRows] = {};
        lv_obj_t* forecastTracks_[kForecastRows] = {};
        lv_obj_t* forecastRanges_[kForecastRows] = {};
        lv_obj_t* forecastHighs_[kForecastRows] = {};
        lv_obj_t* forecastRains_[kForecastRows] = {};
        // La ligne du baromètre : sa carte, la pression, la flèche et le mot de la tendance.
        lv_obj_t* forecastBarometer_ = nullptr;
        lv_obj_t* forecastPressure_ = nullptr;
        lv_obj_t* forecastTrendIcon_ = nullptr;
        lv_obj_t* forecastTrend_ = nullptr;
        TileHandler forecastHandler_ = nullptr;
        int forecastIndex_ = 0;
        static void OnForecastClicked(lv_event_t* event);
        void CreateForecast();

        // ---- L'économie d'écran ----
        lv_obj_t* standbyCover_ = nullptr;      // le voile invisible qui capte le doigt
        std::atomic<bool> standby_{false};      // écran atténué ou éteint (lu aussi par la tâche du LLM)
        TileHandler standbyHandler_ = nullptr;
        int standbyIndex_ = 0;
        static void OnStandbyPressed(lv_event_t* event);
        static void OnStandbyClicked(lv_event_t* event);
        void WakeBacklight();                   // remet la luminosité réglée (verrou déjà pris)

        // ---- Les réglages ----
        lv_obj_t* settings_ = nullptr;          // le panneau
        lv_obj_t* settingsList_ = nullptr;      // la liste des lignes, qui défile sous le doigt
        lv_obj_t* quotesSwitch_ = nullptr;      // l'interrupteur « Citations »
        lv_obj_t* greetingsSwitch_ = nullptr;   // l'interrupteur « Bonjour et bonsoir »
        lv_obj_t* flipSwitch_ = nullptr;        // l'interrupteur « Écran retourné »
        lv_obj_t* volumeSlider_ = nullptr;
        lv_obj_t* volumeValue_ = nullptr;
        lv_obj_t* brightnessSlider_ = nullptr;
        lv_obj_t* brightnessValue_ = nullptr;
        lv_obj_t* idleValue_ = nullptr;         // la durée écrite sur le bouton « Horloge de veille »
        lv_obj_t* standbySwitch_ = nullptr;     // l'interrupteur « Veille automatique »
        lv_obj_t* offText_ = nullptr;           // le mot « Écran éteint après »
        lv_obj_t* offButton_ = nullptr;         // son bouton
        lv_obj_t* offValue_ = nullptr;          // la durée écrite dessus
        lv_obj_t* motionText_ = nullptr;        // les mots « Réveil au mouvement »
        lv_obj_t* motionSwitch_ = nullptr;      // leur interrupteur
        // Les valeurs en cours : écrites par la tâche de LVGL, lues par celle du LLM.
        std::atomic<int> settingVolume_{60};
        std::atomic<int> settingBrightness_{80};
        std::atomic<int> settingIdleSeconds_{60};
        std::atomic<bool> settingAutoStandby_{true};
        std::atomic<int> settingOffSeconds_{15 * 60};
        std::atomic<bool> settingWakeOnMotion_{true};
        std::atomic<bool> settingQuotes_{true};
        std::atomic<bool> settingGreetings_{true};
        std::atomic<bool> settingFlipped_{false};
        std::atomic<bool> flipped_{false};      // le sens dans lequel l'écran est réellement
        ValueHandler volumeHandler_ = nullptr;
        TileHandler settingsHandler_ = nullptr;
        int settingsIndex_ = 0;
        static void OnVolumeChanged(lv_event_t* event);
        static void OnVolumeReleased(lv_event_t* event);
        static void OnBrightnessChanged(lv_event_t* event);
        static void OnIdleChoiceClicked(lv_event_t* event);
        static void OnStandbySwitchChanged(lv_event_t* event);
        static void OnOffChoiceClicked(lv_event_t* event);
        static void OnMotionSwitchChanged(lv_event_t* event);
        static void OnQuotesSwitchChanged(lv_event_t* event);
        static void OnGreetingsSwitchChanged(lv_event_t* event);
        static void OnFlipSwitchChanged(lv_event_t* event);
        static void OnSettingsCloseClicked(lv_event_t* event);
        void CreateSettings();

        // ---- La ligne « Page web » des réglages et son panneau (le code QR) ----
        lv_obj_t* powerValue_ = nullptr;        // la ligne « Batterie » : son texte, à droite
        std::string powerText_;                 // ce texte, gardé même si le panneau n'existe pas encore
        lv_obj_t* webRow_ = nullptr;            // la zone qui capte le doigt sur la ligne
        lv_obj_t* webValue_ = nullptr;          // l'adresse écrite à droite de la ligne
        lv_obj_t* webPanel_ = nullptr;          // le panneau du code QR
        lv_obj_t* webQr_ = nullptr;             // le code
        lv_obj_t* webAddressLabel_ = nullptr;   // l'adresse en clair, sous le code
        lv_obj_t* webNameLabel_ = nullptr;      // le second nom, plus petit
        lv_obj_t* webHint_ = nullptr;           // le mode d'emploi, sous la carte
        WebAccess web_;                         // ce que le panneau doit montrer
        static void OnWebRowClicked(lv_event_t* event);
        static void OnWebCloseClicked(lv_event_t* event);
        void CreateWebPanel();
        void RefreshSettings();                 // remet les libellés et les choix en accord avec les valeurs

        bool started_ = false;
    };

} // namespace companion::ui
