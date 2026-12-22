// ============================================================================
// CompanionScreen.cpp — L'écran du compagnon
// ============================================================================
// Trois zones, de haut en bas : la barre d'état, la carte (visage, phrase,
// légende) et les tuiles. Les réglages de taille et de couleur sont regroupés
// en tête de fichier : c'est là qu'on retouche l'apparence.
// ============================================================================

#include "CompanionScreen.h"

#include <algorithm>   // std::clamp
#include <cmath>       // sinf, cosf : placer les aiguilles de l'horloge
#include <atomic>      // std::atomic : une variable lisible et modifiable par plusieurs tâches sans verrou

#include "bsp/esp-bsp.h"       // le pilote de la carte : rétroéclairage
#include "display_start.h"
#include "esp_heap_caps.h"     // heap_caps_calloc : mémoire en PSRAM pour l'image de la caméra
#include "esp_log.h"
#include "esp_lv_adapter.h"    // le verrou de LVGL
#include "freertos/FreeRTOS.h"  // vTaskDelay : la pause pendant l'envoi d'une copie d'écran
#include "freertos/task.h"
#include "Icons.h"             // les icônes, générées par tools\gen_icons.py
#include "lvgl.h"

// Les fichiers de police intégrés au firmware (voir EMBED_FILES dans CMakeLists.txt) :
// la police Inter en trois « graisses » (épaisseurs de trait). Pour chaque fichier,
// l'éditeur de liens crée deux symboles : son début et sa fin.
extern const uint8_t kRegularStart[] asm("_binary_Inter_400_ttf_start");
extern const uint8_t kRegularEnd[] asm("_binary_Inter_400_ttf_end");
extern const uint8_t kMediumStart[] asm("_binary_Inter_500_ttf_start");
extern const uint8_t kMediumEnd[] asm("_binary_Inter_500_ttf_end");
extern const uint8_t kSemiBoldStart[] asm("_binary_Inter_600_ttf_start");
extern const uint8_t kSemiBoldEnd[] asm("_binary_Inter_600_ttf_end");

namespace companion::ui {

    static const char* TAG = "ui.screen";

    namespace {

        // Petit verrou de portée (RAII) : pris à la création, rendu à l'accolade fermante.
        // On ne peut pas oublier de le rendre, même avec un "return" au milieu.
        //
        // Piège : la documentation de bsp_display_lock dit que 0 attend indéfiniment, mais
        // le code fait le contraire (0 = ne pas attendre du tout, et l'appel échoue si la
        // tâche de LVGL est occupée). On appelle donc directement l'adaptateur, où -1
        // signifie « attendre le temps qu'il faut ».
        class DisplayLock
        {
        public:
            DisplayLock() { esp_lv_adapter_lock(-1); }
            ~DisplayLock() { esp_lv_adapter_unlock(); }
            DisplayLock(const DisplayLock&) = delete;
            DisplayLock& operator=(const DisplayLock&) = delete;
        };

        // ---- Les couleurs (rouge, vert, bleu sur deux chiffres hexadécimaux chacun) ----
        constexpr uint32_t kColorBackground = 0x0E141B;    // le fond de l'écran
        constexpr uint32_t kColorCard = 0x16202A;          // la carte
        constexpr uint32_t kColorTile = 0x1D2B38;          // une tuile au repos
        constexpr uint32_t kColorTilePressed = 0x2C4358;   // une tuile sous le doigt
        constexpr uint32_t kColorTileBusy = 0x151E27;      // une tuile grisée
        constexpr uint32_t kColorTileActive = 0x7A2F26;    // une tuile « en cours » (Pomodoro)
        constexpr uint32_t kColorBarBack = 0x4A1D18;       // le fond de la barre de progression
        constexpr uint32_t kColorBarFill = 0xFFB4A8;       // sa partie remplie
        constexpr uint32_t kColorText = 0xEEF2F5;          // le texte principal
        constexpr uint32_t kColorMuted = 0x9FB0BD;         // le texte secondaire
        constexpr uint32_t kColorDisabled = 0x5F717C;      // le texte d'une tuile grisée
        constexpr uint32_t kColorAccent = 0x7CC4F0;        // les icônes
        constexpr uint32_t kColorSelected = 0xFFC857;      // l'icône de la tuile active (ambre)
        constexpr uint32_t kColorOk = 0x5BD08A;            // Wi-Fi connecté
        constexpr uint32_t kColorDanger = 0x6B2C24;        // le bouton « Oublier »
        constexpr uint32_t kColorGrid = 0x24323F;          // le quadrillage des courbes

        // ---- La disposition ----
        constexpr int kScreenWidth = 320;
        constexpr int kScreenHeight = 480;
        constexpr int kMargin = 12;                          // marge à gauche et à droite
        constexpr int kContentWidth = kScreenWidth - 2 * kMargin;   // 296

        constexpr int kBarHeight = 40;                       // la barre d'état, tout en haut

        constexpr int kTileColumns = 3;
        constexpr int kTileGap = 8;
        constexpr int kTileWidth = (kContentWidth - 2 * kTileGap) / kTileColumns;   // 93
        constexpr int kTileHeight = 76;
        constexpr int kTilesTop = kScreenHeight - kMargin - 2 * kTileHeight - kTileGap;   // 308

        constexpr int kCardTop = kBarHeight + 2;                         // 42
        constexpr int kCardHeight = kTilesTop - 10 - kCardTop;           // 256

        // ---- Le visage, dans le haut de la carte (positions comptées depuis le coin de la carte) ----
        constexpr int kFaceCenterX = kContentWidth / 2;
        constexpr int kEyeCenterY = 40;        // hauteur du centre des yeux
        constexpr int kEyeOffsetX = 36;        // distance entre le milieu et chaque œil
        constexpr int kMouthLineY = 80;        // hauteur de la bouche quand c'est un trait
        constexpr int kMouthArcSize = 58;      // diamètre du cercle dont la bouche courbe est un morceau
        constexpr int kFaceBottom = 102;       // la phrase commence sous cette hauteur

    // La vie du visage : clignements au repos, réactions au toucher, endormissement.
    constexpr int kFaceTouchWidth = 160;   // largeur de la zone sensible posée sur le visage
    constexpr int kFaceTickMs = 250;       // le battement qui fait vivre le visage
    constexpr int kBlinkEveryMinMs = 2500; // un clignement toutes les 2,5 à 6,5 secondes
    constexpr int kBlinkEveryMaxMs = 6500;
    constexpr int kGlanceOffset = 7;       // déplacement des yeux pour un regard de côté
    constexpr int kTapWindowMs = 1500;     // deux appuis plus espacés ne sont pas « de suite »
    constexpr int kTapsToLaugh = 3;        // au troisième appui de suite, il rit
    constexpr int kTapsToSulk = 7;         // au septième, il boude
    constexpr int kSulkMs = 4000;          // … pendant quatre secondes
    constexpr int kDroopMs = 2000;         // temps que mettent les paupières à tomber

    // L'humeur et les décors du visage.
    constexpr uint32_t kColorHat = 0xE5534B;       // le rouge du bonnet
    constexpr uint32_t kColorLens = 0x05080B;      // les verres des lunettes de soleil
    constexpr uint32_t kConfettiColors[] = {0xFFC857, 0x7CC4F0, 0x5BD08A, 0xFF8A7A, 0xC9A0F5};
    constexpr uint32_t kColorSweat = 0x7CC4F0;     // le bleu clair de la goutte de sueur
    constexpr int kHatFaceShift = 16;              // le visage descend d'autant sous le bonnet
    constexpr int kCelebrateMs = 4500;             // durée des confettis d'une fête
    constexpr int kCelebrateLaughMs = 2500;        // durée du rire qui l'accompagne
    constexpr int kSweatFall = 22;                 // course de la goutte de sueur, en points

        // ---- L'écran de visée ----
        constexpr int kViewSize = 320;        // côté de l'image affichée : toute la largeur de l'écran
        constexpr int kViewTop = 44;          // l'image commence sous le titre

        // ---- Les courbes ----
        constexpr int kCurveTop = 44;         // la première courbe commence sous le titre
        constexpr int kCurveBlock = 100;      // hauteur d'un bloc : titre de la courbe + graphique
        constexpr int kCurveHeight = 72;      // hauteur du graphique seul
        constexpr uint32_t kColorPressure = 0xC9A0F5;   // la courbe de pression (violet)
        // Une couleur par courbe : température (ambre), humidité (bleu), air (vert).
        constexpr uint32_t kCurveColors[4] = {kColorSelected, kColorAccent, kColorOk, kColorPressure};

        constexpr const char* kThinkingText = "Je réfléchis...";

        // Les polices, chargées dans Start(). Le nom dit la graisse et la taille.
        const lv_font_t* fontPhrase = nullptr;    // Medium 20 : la phrase
        const lv_font_t* fontSmall = nullptr;     // Regular 13 : légende, mots des tuiles
        const lv_font_t* fontSmallBold = nullptr; // SemiBold 13 : l'heure
        const lv_font_t* fontLabel = nullptr;     // Medium 15 : les lignes des réglages
        const lv_font_t* fontComment = nullptr;   // Medium 17 : le commentaire des prévisions
        const lv_font_t* fontTitle = nullptr;     // SemiBold 18 : temps restant, boutons de la visée
        const lv_font_t* fontClock = nullptr;     // SemiBold 88 : l'heure de l'horloge de veille
        const lv_font_t* fontDigits = nullptr;    // SemiBold 44 : l'heure du réveil, dans son panneau

        // La description de chaque icône pour LVGL (taille, format, adresse des points).
        // LVGL ne recopie pas les points : ces structures doivent vivre autant que l'écran.
        lv_image_dsc_t iconWifi = {};
        lv_image_dsc_t iconTiles[9] = {};     // dans l'ordre de l'énumération Icon
        lv_image_dsc_t iconSettings[11] = {};  // les lignes des réglages
        lv_image_dsc_t iconChevron = {};      // la pointe des boutons de durée
        lv_image_dsc_t iconWeather[6] = {};   // le temps d'un jour : soleil, nuages, pluie, neige, orage, brouillard
        lv_image_dsc_t iconBarometer = {};
        lv_image_dsc_t iconClose = {};        // la croix qui referme un panneau
        lv_image_dsc_t iconBell = {};         // la cloche : le réveil est activé
        lv_image_dsc_t iconArrows[2] = {};    // la pression baisse, la pression monte
        lv_image_dsc_t iconThermometer = {};  // l'horloge de veille : la température de la pièce
        lv_image_dsc_t iconDroplet = {};      // ... et son humidité
        lv_image_dsc_t iconTail = {};         // la pointe de la bulle d'un message
        lv_image_dsc_t iconBadges[3] = {};    // la pastille d'une annonce : coche, croix, « i »

        // L'image de la caméra (écran de visée).
        lv_image_dsc_t viewDescription = {};

        // Remplit la description d'une icône carrée au format A8 (un octet d'opacité par point).
        void DescribeIcon(lv_image_dsc_t& description, const uint8_t* data, int size)
        {
            description.header.magic = LV_IMAGE_HEADER_MAGIC;
            description.header.cf = LV_COLOR_FORMAT_A8;
            description.header.w = size;
            description.header.h = size;
            description.header.stride = size;        // octets par ligne
            description.data_size = size * size;
            description.data = data;
        }

        // Crée une image LVGL à partir d'une icône, teintée de la couleur donnée.
        // Une image A8 n'a pas de couleur à elle : LVGL la peint avec la « recoloration ».
        lv_obj_t* CreateIcon(lv_obj_t* parent, const lv_image_dsc_t& description, uint32_t color)
        {
            lv_obj_t* image = lv_image_create(parent);
            lv_image_set_src(image, &description);
            lv_obj_set_style_image_recolor(image, lv_color_hex(color), 0);
            lv_obj_set_style_image_recolor_opa(image, LV_OPA_COVER, 0);
            return image;
        }

        // Charge une police à la taille demandée (en points d'écran) depuis un fichier intégré.
        // FreeType dessine les caractères à la demande : toutes les lettres accentuées sont
        // disponibles, à n'importe quelle taille.
        //
        // Avec LVGL 9, FreeType veut un CHEMIN de fichier, pas une adresse en mémoire.
        // LVGL fournit pour cela un faux disque en mémoire (« memfs », lettre M) :
        // lv_fs_make_path_from_buffer fabrique un chemin qui désigne nos octets, et
        // FreeType croit lire un fichier. Comparaison C# : un MemoryStream passé à du
        // code qui attend un FileStream.
        //   path : la variable qui gardera le chemin. Elle doit rester valide tant que la
        //          police sert : l'appelant passe une variable "static".
        const lv_font_t* LoadFont(lv_fs_path_ex_t& path, const uint8_t* start, const uint8_t* end, uint32_t size)
        {
            lv_fs_make_path_from_buffer(&path, 'M', start, static_cast<uint32_t>(end - start), "ttf");
            const lv_font_t* font = lv_freetype_font_create(
                reinterpret_cast<const char*>(&path),
                LV_FREETYPE_FONT_RENDER_MODE_BITMAP, size, LV_FREETYPE_FONT_STYLE_NORMAL);
            if (font == nullptr)
            {
                ESP_LOGE(TAG, "Police de taille %u impossible a charger", static_cast<unsigned>(size));
            }

            return font;
        }

        // Crée un libellé avec sa police et sa couleur.
        lv_obj_t* CreateLabel(lv_obj_t* parent, const lv_font_t* font, uint32_t color, const char* text)
        {
            lv_obj_t* label = lv_label_create(parent);
            lv_obj_set_style_text_font(label, font, 0);
            lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
            lv_label_set_text(label, text);
            return label;
        }

        // Le défilement d'une liste sous le doigt (voir Start).
        constexpr uint8_t kScrollStartDistance = 6;   // points parcourus avant que la liste ne suive
        constexpr uint8_t kScrollBrakePercent = 6;    // vitesse perdue à chaque lecture, une fois lâchée

        // Crée un rectangle nu : sans bordure, sans marge, qui ne défile pas et ne capte pas le doigt.
        lv_obj_t* CreateBox(lv_obj_t* parent, uint32_t color, int radius)
        {
            lv_obj_t* box = lv_obj_create(parent);
            lv_obj_remove_style_all(box);     // enlève l'apparence par défaut (bordure, marges, défilement)
            lv_obj_set_style_bg_color(box, lv_color_hex(color), 0);
            lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(box, radius, 0);
            lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_remove_flag(box, LV_OBJ_FLAG_CLICKABLE);
            return box;
        }

        // Nombre d'appels à AnimateEyeX. La tâche de LVGL l'incrémente, la tâche du LLM le lit :
        // std::atomic garantit que la lecture ne tombe jamais au milieu d'une écriture
        // (≈ Interlocked.Increment / Volatile.Read en C#).
        std::atomic<uint32_t> animationCalls{0};

        // Place un œil : un rectangle aux coins arrondis de largeur w et de hauteur h, centré
        // en (centerX, centerY). Avec w == h et des coins « ronds au maximum », c'est un disque ;
        // avec une petite hauteur, c'est un œil plissé ou fermé.
        void PlaceEye(lv_obj_t* eye, int centerX, int centerY, int w, int h)
        {
            lv_obj_set_size(eye, w, h);
            // LVGL positionne un objet par son coin haut gauche : on recule d'une demi-taille.
            lv_obj_set_pos(eye, centerX - w / 2, centerY - h / 2);
        }

        // Fonction appelée par LVGL à chaque image d'une animation : elle reçoit l'objet animé
        // et la valeur courante, ici un décalage horizontal en points.
        void AnimateEyeX(void* eye, int32_t offset)
        {
            lv_obj_set_style_translate_x(static_cast<lv_obj_t*>(eye), offset, 0);
            animationCalls++;   // compteur pour la mesure de fluidité (voir AnimationFrames)
        }

        // Lance le va-et-vient d'un œil : de -6 à +6 points en 500 ms, retour en 500 ms, sans fin.
        // LVGL s'occupe de tout : à chaque rafraîchissement, elle calcule la valeur du moment
        // et appelle AnimateEyeX. Comparaison C# : un Storyboard WPF avec AutoReverse et
        // RepeatBehavior.Forever.
        void StartEyeAnimation(lv_obj_t* eye)
        {
            lv_anim_t animation;
            lv_anim_init(&animation);
            lv_anim_set_var(&animation, eye);
            lv_anim_set_exec_cb(&animation, AnimateEyeX);
            lv_anim_set_values(&animation, -6, 6);
            lv_anim_set_duration(&animation, 500);
            lv_anim_set_reverse_duration(&animation, 500);
            lv_anim_set_repeat_count(&animation, LV_ANIM_REPEAT_INFINITE);
            lv_anim_start(&animation);   // LVGL recopie la structure : elle peut disparaître ensuite
        }

        // Arrête le va-et-vient et remet l'œil à sa place.
        void StopEyeAnimation(lv_obj_t* eye)
        {
            lv_anim_delete(eye, AnimateEyeX);
            lv_obj_set_style_translate_x(eye, 0, 0);
        }

        // Le fondu de la phrase : LVGL fait varier l'opacité du TEXTE de transparent à plein.
        void AnimateTextOpacity(void* label, int32_t opacity)
        {
            lv_obj_set_style_text_opa(static_cast<lv_obj_t*>(label), static_cast<lv_opa_t>(opacity), 0);
        }

        void FadeIn(lv_obj_t* label)
        {
            lv_anim_t animation;
            lv_anim_init(&animation);
            lv_anim_set_var(&animation, label);
            lv_anim_set_exec_cb(&animation, AnimateTextOpacity);
            lv_anim_set_values(&animation, LV_OPA_TRANSP, LV_OPA_COVER);
            lv_anim_set_duration(&animation, 300);
            lv_anim_start(&animation);
        }

    } // namespace

    // -----------------------------------------------------------------------
    // Démarrage
    // -----------------------------------------------------------------------
    bool CompanionScreen::Start()
    {
        if (companion_display_start() == nullptr)
        {
            ESP_LOGE(TAG, "L'ecran n'a pas demarre");
            return false;
        }

        // Le pilote n'allume pas le rétroéclairage tout seul.
        bsp_display_brightness_set(80);

        DisplayLock lock;

        // Les polices. Un chemin par fichier, gardé pour toute la vie du programme ("static").
        static lv_fs_path_ex_t pathPhrase, pathSmall, pathSmallBold, pathTitle, pathClock, pathLabel, pathComment,
            pathDigits;
        fontPhrase = LoadFont(pathPhrase, kMediumStart, kMediumEnd, 20);
        fontSmall = LoadFont(pathSmall, kRegularStart, kRegularEnd, 13);
        fontSmallBold = LoadFont(pathSmallBold, kSemiBoldStart, kSemiBoldEnd, 13);
        fontTitle = LoadFont(pathTitle, kSemiBoldStart, kSemiBoldEnd, 18);
        fontClock = LoadFont(pathClock, kSemiBoldStart, kSemiBoldEnd, 88);
        fontLabel = LoadFont(pathLabel, kMediumStart, kMediumEnd, 15);
        fontComment = LoadFont(pathComment, kMediumStart, kMediumEnd, 17);
        fontDigits = LoadFont(pathDigits, kSemiBoldStart, kSemiBoldEnd, 44);
        if (fontPhrase == nullptr || fontSmall == nullptr || fontSmallBold == nullptr || fontTitle == nullptr ||
            fontClock == nullptr || fontLabel == nullptr)
        {
            return false;
        }

        // Les icônes : une description par dessin, dans l'ordre de l'énumération Icon.
        DescribeIcon(iconWifi, icons::kWifi, icons::kWifiSize);
        DescribeIcon(iconTiles[static_cast<int>(Icon::Air)], icons::kAir, icons::kAirSize);
        DescribeIcon(iconTiles[static_cast<int>(Icon::Cloud)], icons::kCloud, icons::kCloudSize);
        DescribeIcon(iconTiles[static_cast<int>(Icon::Timer)], icons::kTimer, icons::kTimerSize);
        DescribeIcon(iconTiles[static_cast<int>(Icon::Pomodoro)], icons::kPomodoro, icons::kPomodoroSize);
        DescribeIcon(iconTiles[static_cast<int>(Icon::Note)], icons::kNote, icons::kNoteSize);
        DescribeIcon(iconTiles[static_cast<int>(Icon::Bars)], icons::kBars, icons::kBarsSize);
        DescribeIcon(iconTiles[static_cast<int>(Icon::Chart)], icons::kChart, icons::kChartSize);
        DescribeIcon(iconTiles[static_cast<int>(Icon::Sun)], icons::kSun, icons::kSunSize);
        DescribeIcon(iconTiles[static_cast<int>(Icon::Sliders)], icons::kSliders, icons::kSlidersSize);
        DescribeIcon(iconSettings[0], icons::kSpeaker, icons::kSpeakerSize);
        DescribeIcon(iconSettings[1], icons::kBrightness, icons::kBrightnessSize);
        DescribeIcon(iconSettings[2], icons::kClock, icons::kClockSize);
        DescribeIcon(iconSettings[3], icons::kMoon, icons::kMoonSize);
        DescribeIcon(iconSettings[4], icons::kScreen, icons::kScreenSize);
        DescribeIcon(iconSettings[5], icons::kGlobe, icons::kGlobeSize);
        DescribeIcon(iconSettings[6], icons::kPerson, icons::kPersonSize);
        DescribeIcon(iconSettings[7], icons::kQuote, icons::kQuoteSize);
        DescribeIcon(iconSettings[8], icons::kSmile, icons::kSmileSize);
        DescribeIcon(iconSettings[9], icons::kFlip, icons::kFlipSize);
        DescribeIcon(iconSettings[10], icons::kBattery, icons::kBatterySize);
        DescribeIcon(iconThermometer, icons::kThermometer, icons::kThermometerSize);
        DescribeIcon(iconDroplet, icons::kDroplet, icons::kDropletSize);
        DescribeIcon(iconTail, icons::kTail, icons::kTailSize);
        DescribeIcon(iconBadges[0], icons::kBigCheck, icons::kBigCheckSize);
        DescribeIcon(iconBadges[1], icons::kBigCross, icons::kBigCrossSize);
        DescribeIcon(iconBadges[2], icons::kBigInfo, icons::kBigInfoSize);
        DescribeIcon(iconChevron, icons::kChevron, icons::kChevronSize);
        DescribeIcon(iconWeather[0], icons::kDaySun, icons::kDaySunSize);
        DescribeIcon(iconWeather[1], icons::kDayCloud, icons::kDayCloudSize);
        DescribeIcon(iconWeather[2], icons::kDayRain, icons::kDayRainSize);
        DescribeIcon(iconWeather[3], icons::kDaySnow, icons::kDaySnowSize);
        DescribeIcon(iconWeather[4], icons::kDayStorm, icons::kDayStormSize);
        DescribeIcon(iconWeather[5], icons::kDayFog, icons::kDayFogSize);
        DescribeIcon(iconBarometer, icons::kBarometer, icons::kBarometerSize);
        DescribeIcon(iconClose, icons::kClose, icons::kCloseSize);
        DescribeIcon(iconBell, icons::kBell, icons::kBellSize);
        DescribeIcon(iconArrows[0], icons::kArrowDown, icons::kArrowDownSize);
        DescribeIcon(iconArrows[1], icons::kArrowUp, icons::kArrowUpSize);

        // L'écran actif est le « parent » de tout ce qu'on y pose (≈ la fenêtre).
        lv_obj_t* screen = lv_screen_active();
        lv_obj_set_style_bg_color(screen, lv_color_hex(kColorBackground), 0);
        lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

        CreateStatusBar(screen);
        CreateCard(screen);

        // Le défilement des listes. Deux réglages de l'écran tactile (« indev » = input device) :
        //   - la distance que le doigt doit parcourir avant que la liste ne le suive : courte,
        //     pour qu'elle parte tout de suite ;
        //   - le frein de la lancée : quand le doigt lâche la liste en mouvement, elle continue
        //     seule en perdant ce pourcentage de vitesse à chaque lecture de l'écran tactile.
        //     Un frein faible donne une longue glissade.
        for (lv_indev_t* indev = lv_indev_get_next(nullptr); indev != nullptr; indev = lv_indev_get_next(indev))
        {
            if (lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER)
            {
                lv_indev_set_scroll_limit(indev, kScrollStartDistance);
                lv_indev_set_scroll_throw(indev, kScrollBrakePercent);
            }
        }

        started_ = true;
        ESP_LOGI(TAG, "Ecran demarre");
        return true;
    }

    // -----------------------------------------------------------------------
    // La barre d'état
    // -----------------------------------------------------------------------
    void CompanionScreen::CreateStatusBar(lv_obj_t* screen)
    {
        // La date et l'heure, à gauche, centrées en hauteur dans la barre.
        clockLabel_ = CreateLabel(screen, fontSmallBold, kColorText, "");
        lv_obj_align(clockLabel_, LV_ALIGN_TOP_LEFT, kMargin + 2, (kBarHeight - 16) / 2);
    }

    void CompanionScreen::ShowClock(const std::string& text)
    {
        if (!started_)
        {
            return;
        }

        DisplayLock lock;
        lv_label_set_text(clockLabel_, text.c_str());
        if (alarmBell_ != nullptr)
        {
            // La cloche du réveil reste collée à droite de l'heure, dont la largeur change.
            lv_obj_update_layout(clockLabel_);
            lv_obj_align_to(alarmBell_, clockLabel_, LV_ALIGN_OUT_RIGHT_MID, 8, 0);
        }
    }

    void CompanionScreen::ShowWifiButton(TileHandler handler, int index)
    {
        if (!started_ || wifiButton_ != nullptr)
        {
            return;
        }

        DisplayLock lock;
        wifiHandler_ = handler;
        wifiIndex_ = index;

        // Un bouton sans fond, à droite de la barre : l'icône puis le mot « Wi-Fi ».
        // Il n'a un fond que sous le doigt, pour montrer que l'appui est pris.
        wifiButton_ = lv_button_create(lv_screen_active());
        lv_obj_remove_style_all(wifiButton_);
        lv_obj_set_size(wifiButton_, 84, 32);
        lv_obj_align(wifiButton_, LV_ALIGN_TOP_RIGHT, -kMargin + 4, (kBarHeight - 32) / 2);
        lv_obj_set_style_radius(wifiButton_, 10, 0);
        lv_obj_set_style_bg_color(wifiButton_, lv_color_hex(kColorTile), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(wifiButton_, LV_OPA_COVER, LV_STATE_PRESSED);
        // La zone sensible dépasse le bouton de 8 points de chaque côté : plus facile à viser.
        lv_obj_set_ext_click_area(wifiButton_, 8);

        wifiIcon_ = CreateIcon(wifiButton_, iconWifi, kColorMuted);
        lv_obj_align(wifiIcon_, LV_ALIGN_LEFT_MID, 10, 0);

        lv_obj_t* text = CreateLabel(wifiButton_, fontSmall, kColorMuted, "Wi-Fi");
        lv_obj_align(text, LV_ALIGN_LEFT_MID, 10 + icons::kWifiSize + 6, 0);

        // "this" nous sera rendu dans OnWifiClicked.
        lv_obj_add_event_cb(wifiButton_, OnWifiClicked, LV_EVENT_CLICKED, this);
    }

    void CompanionScreen::SetWifiConnected(bool connected)
    {
        if (!started_ || wifiIcon_ == nullptr)
        {
            return;
        }

        DisplayLock lock;
        lv_obj_set_style_image_recolor(wifiIcon_, lv_color_hex(connected ? kColorOk : kColorMuted), 0);
    }

    void CompanionScreen::OnWifiClicked(lv_event_t* event)
    {
        // Tâche LVGL, verrou déjà pris : seulement prévenir, ne rien calculer.
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        if (screen->wifiHandler_ != nullptr)
        {
            screen->wifiHandler_(screen->wifiIndex_);
        }
    }

    // -----------------------------------------------------------------------
    // La carte : le visage, la phrase, la légende
    // -----------------------------------------------------------------------
    void CompanionScreen::CreateCard(lv_obj_t* screen)
    {
        // Un rectangle aux coins arrondis, un peu plus clair que le fond. Tout ce qui est
        // créé « dedans » se positionne par rapport à son coin haut gauche.
        lv_obj_t* card = CreateBox(screen, kColorCard, 16);
        lv_obj_set_size(card, kContentWidth, kCardHeight);
        lv_obj_set_pos(card, kMargin, kCardTop);

        // La scène météo, vide et cachée pour l'instant, dans le haut de la carte. Créée avant
        // le visage : les deux occupent la même place, jamais en même temps.
        scene_.Create(card, kColorBackground);

        CreateFace(card);

        // La légende, en bas de la carte.
        captionLabel_ = CreateLabel(card, fontSmall, kColorMuted, "");
        lv_label_set_long_mode(captionLabel_, LV_LABEL_LONG_MODE_DOTS);   // trop long : « … »
        lv_obj_set_width(captionLabel_, kContentWidth - 24);
        lv_obj_set_style_text_align(captionLabel_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(captionLabel_, LV_ALIGN_BOTTOM_MID, 0, -12);

        // La phrase : elle passe à la ligne toute seule et reste centrée dans la zone
        // comprise entre le visage et la légende.
        phraseLabel_ = CreateLabel(card, fontPhrase, kColorText, "Bonjour !");
        lv_label_set_long_mode(phraseLabel_, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(phraseLabel_, kContentWidth - 28);
        lv_obj_set_style_text_align(phraseLabel_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_line_space(phraseLabel_, 4, 0);
        PlacePhrase();
    }

    void CompanionScreen::PlacePhrase()
    {
        // La zone libre va du bas du visage (ou de la scène météo, plus haute) jusqu'à
        // 34 points du bas de la carte, où se trouve la légende. LV_ALIGN_CENTER place le
        // centre du libellé au centre de la carte, puis on le décale vers le milieu de la zone.
        const int zoneTop = sceneWanted_ ? WeatherScene::kHeight : kFaceBottom + FaceShift();
        const int zoneMiddle = (zoneTop + (kCardHeight - 34)) / 2;
        lv_obj_align(phraseLabel_, LV_ALIGN_CENTER, 0, zoneMiddle - kCardHeight / 2);
    }

    void CompanionScreen::UpdateScene()
    {
        // La scène n'est dessinée (et animée) que si quelqu'un peut la voir : pas pendant un
        // calcul (le visage réfléchit), ni sous un panneau, l'horloge de veille ou le voile
        // de la veille de l'écran. Une scène animée sous un panneau ferait redessiner ce
        // panneau trente fois par seconde pour rien.
        if (sceneWanted_ && !busy_ && !Covered())
        {
            // La scène prend la place du visage.
            StopEyeAnimation(eyeLeft_);
            StopEyeAnimation(eyeRight_);
            for (lv_obj_t* part : {eyeLeft_, eyeRight_, mouthArc_, mouthLine_})
            {
                lv_obj_set_hidden(part, true);
            }
            scene_.Show(sceneSpec_);
            UpdateFaceExtras();   // le bonnet et le reste disparaissent avec le visage
        }
        else
        {
            // Le visage : « réflexion » pendant un calcul, sinon l'expression demandée.
            scene_.Clear();
            lv_obj_set_hidden(eyeLeft_, false);
            lv_obj_set_hidden(eyeRight_, false);
            ApplyFace(ShownFace());   // règle aussi la bouche
        }
    }

    bool CompanionScreen::Covered() const
    {
        for (lv_obj_t* cover :
             {viewfinder_, idleClock_, curves_, forecast_, settings_, webPanel_, alarm_, ringing_, message_,
              standbyCover_})
        {
            // Un panneau pas encore créé vaut nullptr.
            if (cover != nullptr && !lv_obj_has_flag(cover, LV_OBJ_FLAG_HIDDEN))
            {
                return true;
            }
        }
        return false;
    }

    void CompanionScreen::ShowWeatherScene(const WeatherSceneSpec& spec)
    {
        if (!started_)
        {
            return;
        }

        DisplayLock lock;
        sceneWanted_ = true;
        sceneSpec_ = spec;
        PlacePhrase();
        UpdateScene();
    }

    void CompanionScreen::CreateFace(lv_obj_t* parent)
    {
        // Les yeux : deux rectangles blancs aux coins arrondis au maximum.
        // LV_RADIUS_CIRCLE = « aussi rond que possible ».
        for (lv_obj_t** eye : {&eyeLeft_, &eyeRight_})   // boucle sur les deux membres
        {
            *eye = CreateBox(parent, kColorText, LV_RADIUS_CIRCLE);
        }

        // La bouche courbe : un « arc » LVGL. Ce composant est prévu pour servir de jauge
        // (un fond, une partie remplie, un bouton à faire glisser) ; on ne garde que le fond.
        mouthArc_ = lv_arc_create(parent);
        lv_obj_set_size(mouthArc_, kMouthArcSize, kMouthArcSize);
        lv_obj_remove_style(mouthArc_, nullptr, LV_PART_KNOB);        // pas de bouton
        lv_obj_remove_style(mouthArc_, nullptr, LV_PART_INDICATOR);   // pas de partie remplie
        lv_obj_set_clickable(mouthArc_, false);                       // ne réagit pas au doigt
        lv_obj_set_style_arc_color(mouthArc_, lv_color_hex(kColorText), LV_PART_MAIN);
        lv_obj_set_style_arc_rounded(mouthArc_, true, LV_PART_MAIN);  // extrémités arrondies

        // La bouche droite : un rectangle fin aux bouts arrondis.
        mouthLine_ = CreateBox(parent, kColorText, LV_RADIUS_CIRCLE);

        // Les « z » du sommeil : deux lettres, à droite au-dessus des yeux, cachées tant
        // que le visage ne dort pas.
        const char* letters[] = {"z", "Z"};
        for (int i = 0; i < 2; i++)
        {
            sleepMarks_[i] = lv_label_create(parent);
            lv_label_set_text(sleepMarks_[i], letters[i]);
            lv_obj_set_style_text_font(sleepMarks_[i], i == 0 ? fontLabel : fontTitle, 0);
            lv_obj_set_style_text_color(sleepMarks_[i], lv_color_hex(kColorMuted), 0);
            lv_obj_set_pos(sleepMarks_[i], kFaceCenterX + kEyeOffsetX + 22 + i * 14, 22 - i * 18);
            lv_obj_set_hidden(sleepMarks_[i], true);
        }

        CreateFaceExtras(parent);

        // La zone sensible : un rectangle invisible posé sur le visage, qui capte le doigt.
        // (Les yeux et la bouche, eux, ne réagissent pas : CreateBox les rend insensibles.)
        faceTouch_ = CreateBox(parent, kColorCard, 0);
        lv_obj_set_style_bg_opa(faceTouch_, LV_OPA_TRANSP, 0);
        lv_obj_set_size(faceTouch_, kFaceTouchWidth, kFaceBottom);
        lv_obj_set_pos(faceTouch_, kFaceCenterX - kFaceTouchWidth / 2, 0);
        lv_obj_add_flag(faceTouch_, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(faceTouch_, OnFaceClicked, LV_EVENT_CLICKED, this);

        ApplyFace(face_);

        // Le battement du visage : un lv_timer appelle OnFaceTimer à intervalles réguliers,
        // dans la tâche de l'écran. Comparaison C# : un DispatcherTimer de WPF.
        faceTimer_ = lv_timer_create(OnFaceTimer, kFaceTickMs, this);
    }

    // -----------------------------------------------------------------------
    // La vie du visage
    // -----------------------------------------------------------------------
    // Trois choses le rendent vivant, toutes décidées ici sans rien demander au reste du
    // programme :
    //   - au repos, il cligne des yeux à intervalles irréguliers et jette parfois un regard
    //     de côté ;
    //   - touché, il sourit ; touché plusieurs fois de suite, il rit ; si l'on insiste, il
    //     boude et n'écoute plus pendant quelques secondes ;
    //   - endormi, de petits « z » clignotent au-dessus de lui, et un appui le fait sursauter.
    // Rien de tout cela ne tourne quand le visage n'est pas visible (calcul en cours, scène
    // météo, panneau ouvert, horloge de veille) : une animation cachée ferait redessiner
    // l'écran pour rien.

    Face CompanionScreen::ShownFace() const
    {
        // Par ordre de priorité : le calcul, une réaction en cours, l'expression demandée.
        return busy_ ? Face::Thinking : reacting_ ? reaction_ : face_;
    }

    bool CompanionScreen::FaceVisible() const
    {
        return !busy_ && !scene_.Visible() && !Covered();
    }

    void CompanionScreen::React(Face face, int milliseconds)
    {
        reacting_ = true;
        reaction_ = face;
        reactionMs_ = milliseconds;
        if (FaceVisible())
        {
            ApplyFace(ShownFace());
        }
    }

    void CompanionScreen::OnFaceTimer(lv_timer_t* timer)
    {
        static_cast<CompanionScreen*>(lv_timer_get_user_data(timer))->TickFace(kFaceTickMs);
    }

    void CompanionScreen::TickFace(int milliseconds)
    {
        // Les appuis rapprochés sont oubliés après un moment de calme.
        if (tapWindowMs_ > 0)
        {
            tapWindowMs_ -= milliseconds;
            if (tapWindowMs_ <= 0)
            {
                taps_ = 0;
            }
        }

        if (celebrateMs_ > 0)
        {
            celebrateMs_ -= milliseconds;   // la fête s'éteint toute seule
        }

        const bool visible = FaceVisible();
        ShowSleepMarks(visible && ShownFace() == Face::Sleepy);
        UpdateFaceExtras();

        // Une réaction dure un temps donné, puis l'expression demandée revient.
        if (reacting_)
        {
            reactionMs_ -= milliseconds;
            if (reactionMs_ <= 0)
            {
                reacting_ = false;
                sulking_ = false;
                if (visible)
                {
                    ApplyFace(ShownFace());
                }
            }
            return;
        }

        // Au repos : un clignement de temps en temps, parfois un regard de côté. Pas quand
        // il dort ou réfléchit, ni pendant que ses paupières tombent.
        const Face shown = ShownFace();
        if (!visible || shown == Face::Sleepy || shown == Face::Thinking ||
            lv_anim_get(this, AnimateDroop) != nullptr)
        {
            return;
        }

        idleMs_ -= milliseconds;
        if (idleMs_ <= 0)
        {
            // lv_rand(a, b) : un nombre au hasard entre a et b compris.
            idleMs_ = static_cast<int>(lv_rand(kBlinkEveryMinMs, kBlinkEveryMaxMs));
            if (lv_rand(0, 4) == 0)
            {
                Glance();
            }
            else
            {
                Blink();
            }
        }

        // L'humeur : un geste de temps en temps, quand le visage est serein. (La goutte de
        // sueur, elle, est tenue par UpdateFaceExtras : elle coule sans arrêt.)
        if (shown != Face::Serene || mood_ == Mood::None || mood_ == Mood::Hot)
        {
            return;
        }

        moodMs_ -= milliseconds;
        if (moodMs_ <= 0)
        {
            switch (mood_)
            {
            case Mood::Cold:
                Shiver();
                moodMs_ = static_cast<int>(lv_rand(2500, 4500));
                break;
            case Mood::Tired:
                React(Face::Yawning, 1800);
                moodMs_ = static_cast<int>(lv_rand(9000, 16000));
                break;
            case Mood::Stuffy:
                React(Face::Worried, 1500);
                moodMs_ = static_cast<int>(lv_rand(7000, 12000));
                break;
            default:
                break;
            }
        }
    }

    // Le frisson : les yeux tremblent quelques fois, très vite.
    void CompanionScreen::Shiver()
    {
        lv_anim_t animation;
        lv_anim_init(&animation);
        lv_anim_set_var(&animation, this);
        lv_anim_set_exec_cb(&animation, AnimateGlance);
        lv_anim_set_values(&animation, 0, 3);
        lv_anim_set_duration(&animation, 40);
        lv_anim_set_reverse_duration(&animation, 40);
        lv_anim_set_repeat_count(&animation, 8);
        lv_anim_start(&animation);
    }

    // -----------------------------------------------------------------------
    // L'humeur et les décors du visage
    // -----------------------------------------------------------------------
    // Tout est dessiné avec des rectangles arrondis, comme le visage : pas d'image.
    //   - la goutte de sueur : un petit ovale bleu qui descend le long de la tempe ;
    //   - le bonnet : une calotte rouge, un bord blanc par-dessus, un pompon ;
    //   - les lunettes de soleil : deux verres sombres cerclés de blanc et un pont ;
    //   - les confettis : de petits carrés de couleur qui tombent sans fin.

    namespace {
        // La goutte : « progress » va de 0 à 100. Elle descend, et s'efface sur la fin.
        void AnimateSweat(void* drop, int32_t progress)
        {
            auto* object = static_cast<lv_obj_t*>(drop);
            lv_obj_set_style_translate_y(object, progress * kSweatFall / 100, 0);
            const int32_t opacity = progress < 60 ? LV_OPA_COVER : LV_OPA_COVER * (100 - progress) / 40;
            lv_obj_set_style_bg_opa(object, static_cast<lv_opa_t>(opacity), 0);
        }

        void AnimateConfetti(void* piece, int32_t y)
        {
            lv_obj_set_style_translate_y(static_cast<lv_obj_t*>(piece), y, 0);
        }
    }

    void CompanionScreen::CreateFaceExtras(lv_obj_t* parent)
    {
        // Le bonnet, au-dessus des yeux. L'ordre de création est l'ordre d'empilement : le
        // bord blanc recouvre le bas de la calotte.
        hatParts_[0] = CreateBox(parent, kColorHat, 16);
        lv_obj_set_size(hatParts_[0], 78, 40);
        lv_obj_set_pos(hatParts_[0], kFaceCenterX - 39, 2);
        hatParts_[1] = CreateBox(parent, kColorText, 6);
        lv_obj_set_size(hatParts_[1], 96, 12);
        lv_obj_set_pos(hatParts_[1], kFaceCenterX - 48, 27);
        // Le pompon retombe sur le côté, juste au-dessus du bord.
        hatParts_[2] = CreateBox(parent, kColorText, LV_RADIUS_CIRCLE);
        lv_obj_set_size(hatParts_[2], 18, 18);
        lv_obj_set_pos(hatParts_[2], kFaceCenterX + 36, 10);

        // Les lunettes de soleil, par-dessus les yeux.
        for (int i = 0; i < 2; i++)
        {
            glasses_[i] = CreateBox(parent, kColorLens, 10);
            lv_obj_set_size(glasses_[i], 44, 28);
            lv_obj_set_pos(glasses_[i], kFaceCenterX + (i == 0 ? -kEyeOffsetX : kEyeOffsetX) - 22, kEyeCenterY - 14);
            lv_obj_set_style_border_width(glasses_[i], 3, 0);
            lv_obj_set_style_border_color(glasses_[i], lv_color_hex(kColorText), 0);
        }
        glasses_[2] = CreateBox(parent, kColorText, 2);
        lv_obj_set_size(glasses_[2], 2 * kEyeOffsetX - 44 + 4, 3);
        lv_obj_set_pos(glasses_[2], kFaceCenterX - (2 * kEyeOffsetX - 44 + 4) / 2, kEyeCenterY - 6);

        // La goutte de sueur, à la tempe droite.
        sweat_ = CreateBox(parent, kColorSweat, LV_RADIUS_CIRCLE);
        lv_obj_set_size(sweat_, 10, 15);
        lv_obj_set_pos(sweat_, kFaceCenterX + kEyeOffsetX + 24, kEyeCenterY - 24);

        // Les confettis, répartis sur la largeur de la carte, au-dessus de son bord.
        for (int i = 0; i < kConfettiCount; i++)
        {
            confetti_[i] = CreateBox(parent, kConfettiColors[i % std::size(kConfettiColors)], 1);
            const int side = 5 + (i * 3) % 4;   // de 5 à 8 points : ils ne sont pas tous pareils
            lv_obj_set_size(confetti_[i], side, side);
            lv_obj_set_pos(confetti_[i], 14 + i * (kContentWidth - 34) / (kConfettiCount - 1), -8);
        }

        for (lv_obj_t* part : hatParts_) { lv_obj_set_hidden(part, true); }
        for (lv_obj_t* part : glasses_) { lv_obj_set_hidden(part, true); }
        for (lv_obj_t* part : confetti_) { lv_obj_set_hidden(part, true); }
        lv_obj_set_hidden(sweat_, true);
    }

    void CompanionScreen::UpdateFaceExtras()
    {
        if (sweat_ == nullptr)
        {
            return;   // appelée pendant la création du visage, avant celle des décors
        }

        // « Dessiné » : les yeux sont à l'écran (même sous un panneau, qui les cache sans
        // rien coûter). « Visible » : on les voit vraiment, et une animation a un sens.
        const bool drawn = !scene_.Visible() && !lv_obj_has_flag(eyeLeft_, LV_OBJ_FLAG_HIDDEN);
        const bool visible = drawn && FaceVisible();
        const Face shown = ShownFace();

        // La goutte suit le visage quand il descend sous le bonnet.
        lv_obj_set_y(sweat_, kEyeCenterY - 24 + FaceShift());

        // Le bonnet reste tant que le visage est dessiné, quelle que soit l'expression.
        for (lv_obj_t* part : hatParts_)
        {
            lv_obj_set_hidden(part, !(drawn && decor_ == FaceDecor::WinterHat));
        }

        // Les lunettes cachent les yeux : seulement sur un visage serein ou joyeux, pour ne
        // pas masquer une expression qui passe par eux (inquiet, endormi, en réflexion…).
        const bool glassesOn = drawn && decor_ == FaceDecor::Sunglasses && (shown == Face::Serene || shown == Face::Joyful);
        for (lv_obj_t* part : glasses_)
        {
            lv_obj_set_hidden(part, !glassesOn);
        }

        // La goutte de sueur : elle coule sans fin, tant que le visage serein est visible.
        const bool sweatWanted = visible && mood_ == Mood::Hot && shown == Face::Serene;
        if (sweatWanted != sweatOn_)
        {
            sweatOn_ = sweatWanted;
            lv_anim_delete(sweat_, AnimateSweat);
            lv_obj_set_hidden(sweat_, !sweatWanted);
            if (sweatWanted)
            {
                lv_anim_t animation;
                lv_anim_init(&animation);
                lv_anim_set_var(&animation, sweat_);
                lv_anim_set_exec_cb(&animation, AnimateSweat);
                lv_anim_set_values(&animation, 0, 100);
                lv_anim_set_duration(&animation, 1500);
                lv_anim_set_repeat_delay(&animation, 1800);
                lv_anim_set_repeat_count(&animation, LV_ANIM_REPEAT_INFINITE);
                lv_anim_start(&animation);
            }
        }

        // Les confettis : chacun tombe à sa vitesse et repart d'en haut, sans fin.
        const bool confettiWanted = visible && (decor_ == FaceDecor::Confetti || celebrateMs_ > 0);
        if (confettiWanted != confettiOn_)
        {
            confettiOn_ = confettiWanted;
            for (int i = 0; i < kConfettiCount; i++)
            {
                lv_anim_delete(confetti_[i], AnimateConfetti);
                lv_obj_set_hidden(confetti_[i], !confettiWanted);
                if (confettiWanted)
                {
                    lv_anim_t animation;
                    lv_anim_init(&animation);
                    lv_anim_set_var(&animation, confetti_[i]);
                    lv_anim_set_exec_cb(&animation, AnimateConfetti);
                    lv_anim_set_values(&animation, 0, kFaceBottom + 8);
                    lv_anim_set_duration(&animation, 1700 + (i * 37) % 5 * 260);
                    lv_anim_set_delay(&animation, (i * 53) % 7 * 230);
                    lv_anim_set_repeat_count(&animation, LV_ANIM_REPEAT_INFINITE);
                    lv_anim_start(&animation);
                }
            }
        }
    }

    void CompanionScreen::Celebrate()
    {
        if (!started_)
        {
            return;
        }

        DisplayLock lock;
        celebrateMs_ = kCelebrateMs;
        React(Face::Laughing, kCelebrateLaughMs);
        if (FaceVisible())
        {
            Bounce();
        }
        UpdateFaceExtras();
    }

    void CompanionScreen::SetMood(Mood mood)
    {
        if (!started_)
        {
            return;
        }

        DisplayLock lock;
        if (mood != mood_)
        {
            mood_ = mood;
            moodMs_ = 3000;   // le premier geste arrive vite : on voit que l'humeur a changé
            UpdateFaceExtras();
        }
    }

    void CompanionScreen::SetFaceDecor(FaceDecor decor)
    {
        if (!started_)
        {
            return;
        }

        DisplayLock lock;
        if (decor != decor_)
        {
            decor_ = decor;

            // Le bonnet fait descendre le visage, donc aussi la phrase : on redessine le
            // visage à sa nouvelle hauteur et on replace la phrase dans la zone restante.
            if (!busy_ && !scene_.Visible())
            {
                ApplyFace(ShownFace());
            }
            UpdateFaceExtras();
            PlacePhrase();
        }
    }

    // Le bonnet a besoin de place au-dessus des yeux : tout le visage descend un peu.
    int CompanionScreen::FaceShift() const
    {
        return decor_ == FaceDecor::WinterHat ? kHatFaceShift : 0;
    }

    // Les animations ci-dessous passent « this » à LVGL comme objet animé : la fonction
    // appelée à chaque image retrouve ainsi l'écran, et règle les deux yeux à la fois.

    // La hauteur des yeux, en pour cent de celle de l'expression : 100 = ouverts.
    void CompanionScreen::AnimateBlink(void* self, int32_t percent)
    {
        auto* screen = static_cast<CompanionScreen*>(self);
        const int height = std::max(3, screen->eyeHeight_ * static_cast<int>(percent) / 100);
        PlaceEye(screen->eyeLeft_, kFaceCenterX - kEyeOffsetX, screen->eyeY_, screen->eyeWidth_, height);
        PlaceEye(screen->eyeRight_, kFaceCenterX + kEyeOffsetX, screen->eyeY_, screen->eyeWidth_, height);
    }

    // Même réglage, sous un autre nom : LVGL reconnaît une animation à sa fonction, et le
    // clignement ne doit pas être confondu avec les paupières qui tombent.
    void CompanionScreen::AnimateDroop(void* self, int32_t percent)
    {
        AnimateBlink(self, percent);
    }

    void CompanionScreen::AnimateGlance(void* self, int32_t offset)
    {
        auto* screen = static_cast<CompanionScreen*>(self);
        lv_obj_set_style_translate_x(screen->eyeLeft_, offset, 0);
        lv_obj_set_style_translate_x(screen->eyeRight_, offset, 0);
    }

    void CompanionScreen::AnimateBounce(void* self, int32_t offset)
    {
        auto* screen = static_cast<CompanionScreen*>(self);
        for (lv_obj_t* part : {screen->eyeLeft_, screen->eyeRight_, screen->mouthArc_, screen->mouthLine_})
        {
            lv_obj_set_style_translate_y(part, offset + screen->FaceShift(), 0);
        }
    }

    // Un clignement : les yeux se ferment en 70 ms, restent clos un instant, se rouvrent.
    void CompanionScreen::Blink()
    {
        lv_anim_t animation;
        lv_anim_init(&animation);
        lv_anim_set_var(&animation, this);
        lv_anim_set_exec_cb(&animation, AnimateBlink);
        lv_anim_set_values(&animation, 100, 8);
        lv_anim_set_duration(&animation, 70);
        lv_anim_set_reverse_delay(&animation, 40);
        lv_anim_set_reverse_duration(&animation, 90);
        lv_anim_start(&animation);
    }

    // Un regard de côté : les yeux glissent, s'attardent, reviennent.
    void CompanionScreen::Glance()
    {
        const int side = lv_rand(0, 1) == 0 ? -kGlanceOffset : kGlanceOffset;
        lv_anim_t animation;
        lv_anim_init(&animation);
        lv_anim_set_var(&animation, this);
        lv_anim_set_exec_cb(&animation, AnimateGlance);
        lv_anim_set_values(&animation, 0, side);
        lv_anim_set_duration(&animation, 200);
        lv_anim_set_reverse_delay(&animation, 600);
        lv_anim_set_reverse_duration(&animation, 200);
        lv_anim_start(&animation);
    }

    // Le rire : tout le visage tressaute quatre fois.
    void CompanionScreen::Bounce()
    {
        lv_anim_t animation;
        lv_anim_init(&animation);
        lv_anim_set_var(&animation, this);
        lv_anim_set_exec_cb(&animation, AnimateBounce);
        lv_anim_set_values(&animation, 0, -6);
        lv_anim_set_duration(&animation, 90);
        lv_anim_set_reverse_duration(&animation, 90);
        lv_anim_set_repeat_count(&animation, 4);
        lv_anim_start(&animation);
    }

    void CompanionScreen::ShowSleepMarks(bool on)
    {
        if (on == sleepMarksOn_)
        {
            return;
        }
        sleepMarksOn_ = on;

        for (int i = 0; i < 2; i++)
        {
            lv_anim_delete(sleepMarks_[i], AnimateTextOpacity);
            lv_obj_set_hidden(sleepMarks_[i], !on);
            if (on)
            {
                // Chaque lettre apparaît et s'efface sans fin, la seconde en décalé.
                lv_anim_t animation;
                lv_anim_init(&animation);
                lv_anim_set_var(&animation, sleepMarks_[i]);
                lv_anim_set_exec_cb(&animation, AnimateTextOpacity);
                lv_anim_set_values(&animation, LV_OPA_TRANSP, LV_OPA_COVER);
                lv_anim_set_duration(&animation, 900);
                lv_anim_set_reverse_duration(&animation, 900);
                lv_anim_set_delay(&animation, i * 600);
                lv_anim_set_repeat_count(&animation, LV_ANIM_REPEAT_INFINITE);
                lv_obj_set_style_text_opa(sleepMarks_[i], LV_OPA_TRANSP, 0);
                lv_anim_start(&animation);
            }
        }
    }

    // On a touché le visage. Tâche de l'écran, verrou déjà pris.
    void CompanionScreen::OnFaceClicked(lv_event_t* event)
    {
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        if (!screen->FaceVisible() || screen->sulking_)
        {
            return;   // la scène météo est à sa place, ou il boude
        }

        FaceTouch touch = FaceTouch::Tickle;
        if (screen->ShownFace() == Face::Sleepy)
        {
            // Il dormait : il sursaute, puis reprend son expression de tous les jours.
            screen->face_ = Face::Serene;
            screen->React(Face::Startled, 700);
            touch = FaceTouch::Wake;
        }
        else
        {
            screen->taps_++;
            screen->tapWindowMs_ = kTapWindowMs;
            if (screen->taps_ >= kTapsToSulk)
            {
                screen->taps_ = 0;
                screen->sulking_ = true;
                screen->React(Face::Sulking, kSulkMs);
                touch = FaceTouch::Sulk;
            }
            else if (screen->taps_ >= kTapsToLaugh)
            {
                screen->React(Face::Laughing, 1200);
                screen->Bounce();
                touch = FaceTouch::Laugh;
            }
            else
            {
                screen->React(Face::Joyful, 1200);
            }
        }

        if (screen->faceHandler_ != nullptr)
        {
            screen->faceHandler_(touch);
        }
    }

    void CompanionScreen::SetFaceHandler(FaceHandler handler)
    {
        DisplayLock lock;
        faceHandler_ = handler;
    }

    void CompanionScreen::FallAsleep()
    {
        if (!started_)
        {
            return;
        }

        DisplayLock lock;
        if (face_ == Face::Sleepy)
        {
            return;
        }

        reacting_ = false;
        sulking_ = false;
        if (!FaceVisible())
        {
            face_ = Face::Sleepy;   // personne ne le voit : il dort tout de suite
            return;
        }

        // Les paupières tombent lentement ; à la fin de l'animation, il dort pour de bon.
        ApplyFace(face_);
        lv_anim_t animation;
        lv_anim_init(&animation);
        lv_anim_set_var(&animation, this);
        lv_anim_set_exec_cb(&animation, AnimateDroop);
        lv_anim_set_values(&animation, 100, 20);
        lv_anim_set_duration(&animation, kDroopMs);
        lv_anim_set_completed_cb(&animation, [](lv_anim_t* done) {
            auto* screen = static_cast<CompanionScreen*>(done->var);
            screen->face_ = Face::Sleepy;
            if (screen->FaceVisible())
            {
                screen->ApplyFace(screen->ShownFace());
            }
        });
        lv_anim_start(&animation);
    }

    void CompanionScreen::ApplyFace(Face face)
    {
        // Toute expression commence par arrêter l'animation des yeux, au cas où la
        // précédente était « réflexion ».
        StopEyeAnimation(eyeLeft_);
        StopEyeAnimation(eyeRight_);

        // … et les petites animations du visage vivant, qui partent de l'expression dessinée.
        lv_anim_delete(this, AnimateBlink);
        lv_anim_delete(this, AnimateDroop);
        lv_anim_delete(this, AnimateGlance);
        lv_anim_delete(this, AnimateBounce);
        for (lv_obj_t* part : {eyeLeft_, eyeRight_, mouthArc_, mouthLine_})
        {
            lv_obj_set_style_translate_y(part, FaceShift(), 0);
        }

        // Chaque expression se résume à cinq réglages : la taille des yeux, leur hauteur,
        // et la bouche (un trait d'une certaine largeur, ou une courbe entre deux angles).
        int eyeWidth = 26;
        int eyeHeight = 26;
        int eyeY = kEyeCenterY;
        int lineWidth = 0;        // 0 : pas de trait, la bouche est une courbe
        int lineHeight = 5;       // épaisseur du trait ; plus haut, la bouche devient un « o »
        int arcStart = 0;         // angles de la courbe, en degrés (voir plus bas)
        int arcEnd = 0;
        int arcWidth = 5;         // épaisseur du trait de la courbe

        // Les angles d'un arc LVGL : 0° pointe à droite, et on tourne dans le sens des
        // aiguilles d'une montre. 90° est donc EN BAS. Un sourire est le bas d'un cercle
        // (de 40° à 140°) ; une moue est le haut d'un cercle (de 220° à 320°).
        switch (face)
        {
        case Face::Serene:
            arcStart = 40; arcEnd = 140;
            break;
        case Face::Focused:
            eyeHeight = 11;                 // yeux plissés
            lineWidth = 32;
            break;
        case Face::Worried:
            eyeWidth = 24; eyeHeight = 30;  // yeux un peu écarquillés
            arcStart = 220; arcEnd = 320;
            break;
        case Face::Sleepy:
            eyeHeight = 5;                  // yeux fermés : deux traits
            eyeY = kEyeCenterY + 6;
            lineWidth = 16;
            break;
        case Face::Joyful:
            arcStart = 15; arcEnd = 165;    // grand sourire
            arcWidth = 6;
            break;
        case Face::Thinking:
            eyeWidth = 22; eyeHeight = 22;
            eyeY = kEyeCenterY - 6;         // regard vers le haut
            lineWidth = 18;
            break;
        case Face::Laughing:
            eyeHeight = 9;                  // yeux plissés par le rire
            arcStart = 10; arcEnd = 170;    // très grand sourire
            arcWidth = 7;
            break;
        case Face::Sulking:
            eyeHeight = 12;                 // yeux mi-clos
            eyeY = kEyeCenterY + 2;
            arcStart = 235; arcEnd = 305;   // petite moue
            break;
        case Face::Startled:
            eyeWidth = 30; eyeHeight = 34;  // yeux écarquillés
            lineWidth = 12; lineHeight = 12;   // petite bouche ronde
            break;
        case Face::Yawning:
            eyeHeight = 5;                  // yeux fermés
            eyeY = kEyeCenterY + 4;
            lineWidth = 18; lineHeight = 22;   // bouche grande ouverte
            break;
        }

        // Retenus pour les animations (clignement, paupières), qui en partent et y reviennent.
        eyeWidth_ = eyeWidth;
        eyeHeight_ = eyeHeight;
        eyeY_ = eyeY;

        PlaceEye(eyeLeft_, kFaceCenterX - kEyeOffsetX, eyeY, eyeWidth, eyeHeight);
        PlaceEye(eyeRight_, kFaceCenterX + kEyeOffsetX, eyeY, eyeWidth, eyeHeight);

        if (lineWidth > 0)
        {
            // Bouche droite : on montre le trait et on cache la courbe.
            lv_obj_set_size(mouthLine_, lineWidth, lineHeight);
            lv_obj_set_pos(mouthLine_, kFaceCenterX - lineWidth / 2, kMouthLineY - lineHeight / 2);
            lv_obj_set_hidden(mouthLine_, false);
            lv_obj_set_hidden(mouthArc_, true);
        }
        else
        {
            // Bouche courbe. Le sourire est le BAS d'un cercle : on remonte le cercle pour
            // que son bas tombe à la hauteur de la bouche. La moue est le HAUT d'un cercle :
            // on le descend. Dans les deux cas la bouche reste à peu près au même endroit.
            const bool smile = arcStart < 180;
            const int top = smile ? kMouthLineY + 7 - kMouthArcSize : kMouthLineY - 7;
            lv_obj_set_pos(mouthArc_, kFaceCenterX - kMouthArcSize / 2, top);
            lv_arc_set_bg_angles(mouthArc_, arcStart, arcEnd);
            lv_obj_set_style_arc_width(mouthArc_, arcWidth, LV_PART_MAIN);
            lv_obj_set_hidden(mouthArc_, false);
            lv_obj_set_hidden(mouthLine_, true);
        }

        if (face == Face::Thinking)
        {
            StartEyeAnimation(eyeLeft_);
            StartEyeAnimation(eyeRight_);
        }

        UpdateFaceExtras();   // la goutte, le bonnet, les lunettes : selon l'expression dessinée
    }

    void CompanionScreen::SetFace(Face face)
    {
        if (!started_)
        {
            return;
        }

        DisplayLock lock;
        if (face != face_)
        {
            reacting_ = false;   // une NOUVELLE expression met fin à une réaction en cours
            sulking_ = false;
        }
        face_ = face;            // retenue dans tous les cas
        if (!busy_ && !scene_.Visible())
        {
            ApplyFace(ShownFace());   // dessinée tout de suite, sauf pendant un calcul ou sous la scène météo
        }
    }

    void CompanionScreen::ShowPhrase(const std::string& text, bool keepScene)
    {
        if (!started_)
        {
            return;
        }

        DisplayLock lock;
        if (!keepScene && sceneWanted_)
        {
            // Une phrase qui ne parle pas de météo : la scène s'en va, le visage revient.
            sceneWanted_ = false;
            PlacePhrase();
            UpdateScene();
        }

        // lv_label_set_text recopie le texte : la std::string peut disparaître ensuite.
        lv_label_set_text(phraseLabel_, text.c_str());
        if (drafting_)
        {
            drafting_ = false;   // la phrase s'est écrite sous les yeux : pas de fondu
        }
        else
        {
            FadeIn(phraseLabel_);
        }
    }

    void CompanionScreen::ShowPhraseDraft(const std::string& text)
    {
        if (!started_)
        {
            return;
        }

        DisplayLock lock;
        if (!drafting_)
        {
            // Premier morceau : un fondu de la phrase précédente a pu rester en route.
            drafting_ = true;
            lv_anim_delete(phraseLabel_, AnimateTextOpacity);
            lv_obj_set_style_text_opa(phraseLabel_, LV_OPA_COVER, 0);
        }
        lv_label_set_text(phraseLabel_, text.c_str());
    }

    void CompanionScreen::ShowCaption(const std::string& text)
    {
        if (!started_)
        {
            return;
        }

        DisplayLock lock;
        caption_ = text;
        if (!busy_)
        {
            lv_label_set_text(captionLabel_, text.c_str());
        }
    }

    // -----------------------------------------------------------------------
    // Les tuiles
    // -----------------------------------------------------------------------
    void CompanionScreen::ShowTiles(std::span<const TileSpec> tiles, TileHandler handler)
    {
        if (!started_ || tileCount_ > 0)
        {
            return;
        }

        DisplayLock lock;
        tileHandler_ = handler;
        lv_obj_t* screen = lv_screen_active();

        for (size_t i = 0; i < tiles.size() && tileCount_ < kMaxTiles; i++)
        {
            TileSlot& slot = tiles_[tileCount_];   // "&" : une référence, pas une copie
            slot.screen = this;
            slot.index = tileCount_;

            // Un bouton LVGL, débarrassé de son apparence par défaut : on règle tout nous-mêmes.
            slot.button = lv_button_create(screen);
            lv_obj_remove_style_all(slot.button);
            lv_obj_set_size(slot.button, kTileWidth, kTileHeight);
            lv_obj_set_style_radius(slot.button, 14, 0);
            lv_obj_set_style_bg_opa(slot.button, LV_OPA_COVER, 0);
            // Le dernier paramètre dit pour quel ÉTAT du bouton le style vaut :
            // 0 = état normal, LV_STATE_PRESSED = doigt posé.
            lv_obj_set_style_bg_color(slot.button, lv_color_hex(kColorTilePressed), LV_STATE_PRESSED);

            // Position : "%" est le reste de la division (la colonne), "/" le quotient (la rangée).
            const int column = tileCount_ % kTileColumns;
            const int row = tileCount_ / kTileColumns;
            lv_obj_set_pos(slot.button,
                           kMargin + column * (kTileWidth + kTileGap),
                           kTilesTop + row * (kTileHeight + kTileGap));

            // Mode normal : l'icône en haut, le mot en bas.
            slot.icon = CreateIcon(slot.button, iconTiles[static_cast<int>(tiles[i].icon)], kColorAccent);
            lv_obj_align(slot.icon, LV_ALIGN_TOP_MID, 0, 14);

            slot.label = CreateLabel(slot.button, fontSmall, kColorText, tiles[i].label);
            lv_obj_align(slot.label, LV_ALIGN_TOP_MID, 0, 47);

            // Mode « en cours » : un texte en gros et une barre de progression, cachés au départ.
            slot.bigText = CreateLabel(slot.button, fontTitle, kColorText, "");
            lv_obj_align(slot.bigText, LV_ALIGN_TOP_MID, 0, 9);

            slot.barBack = CreateBox(slot.button, kColorBarBack, 2);
            lv_obj_set_size(slot.barBack, kTileWidth - 24, 4);
            lv_obj_align(slot.barBack, LV_ALIGN_TOP_LEFT, 12, 60);

            slot.barFill = CreateBox(slot.button, kColorBarFill, 2);
            lv_obj_set_size(slot.barFill, 4, 4);
            lv_obj_align(slot.barFill, LV_ALIGN_TOP_LEFT, 12, 60);

            StyleTile(slot);

            // Abonnement à l'événement « appui terminé » (≈ button.Click += OnTileClicked).
            // Le dernier paramètre nous sera rendu tel quel dans OnTileClicked : c'est
            // l'adresse du TileSlot, qui dit de quelle tuile il s'agit.
            lv_obj_add_event_cb(slot.button, OnTileClicked, LV_EVENT_CLICKED, &slot);

            tileCount_++;
        }

        ESP_LOGI(TAG, "%d tuile(s) affichee(s)", tileCount_);
    }

    // Règle les couleurs d'une tuile et montre les bons objets, selon qu'elle est « en
    // cours » ou non et que le compagnon est occupé ou non. Verrou déjà pris.
    void CompanionScreen::StyleTile(TileSlot& slot)
    {
        // Une tuile est « éteinte » pendant un calcul (toutes le sont alors), ou pour de bon
        // si elle est hors service.
        const bool off = busy_ || slot.disabled;
        const uint32_t background = off ? kColorTileBusy : (slot.inProgress ? kColorTileActive : kColorTile);
        const uint32_t text = off ? kColorDisabled : kColorText;

        lv_obj_set_style_bg_color(slot.button, lv_color_hex(background), 0);
        lv_obj_set_style_text_color(slot.label, lv_color_hex(text), 0);
        lv_obj_set_style_text_color(slot.bigText, lv_color_hex(text), 0);
        // L'icône : grise pendant un calcul, ambre pour la tuile active, bleue sinon.
        const uint32_t icon = off ? kColorDisabled : (slot.index == selectedTile_ ? kColorSelected : kColorAccent);
        lv_obj_set_style_image_recolor(slot.icon, lv_color_hex(icon), 0);

        lv_obj_set_hidden(slot.icon, slot.inProgress);
        lv_obj_set_hidden(slot.bigText, !slot.inProgress);
        lv_obj_set_hidden(slot.barBack, !slot.inProgress);
        lv_obj_set_hidden(slot.barFill, !slot.inProgress);
        // Le mot remonte un peu en mode « en cours », pour laisser la place à la barre.
        lv_obj_align(slot.label, LV_ALIGN_TOP_MID, 0, slot.inProgress ? 36 : 47);

        if (off)
        {
            lv_obj_add_state(slot.button, LV_STATE_DISABLED);   // ne répond plus au doigt
        }
        else
        {
            lv_obj_remove_state(slot.button, LV_STATE_DISABLED);
        }
    }

    void CompanionScreen::SetTileLabel(int tileIndex, const std::string& text)
    {
        if (!started_ || tileIndex < 0 || tileIndex >= tileCount_)
        {
            return;
        }

        DisplayLock lock;
        lv_label_set_text(tiles_[tileIndex].label, text.c_str());
    }

    void CompanionScreen::SetTileProgress(int tileIndex, const std::string& text, int percent)
    {
        if (!started_ || tileIndex < 0 || tileIndex >= tileCount_)
        {
            return;
        }

        DisplayLock lock;
        TileSlot& slot = tiles_[tileIndex];
        lv_label_set_text(slot.bigText, text.c_str());

        // La partie remplie : une largeur proportionnelle, au moins 4 points pour rester visible.
        const int full = kTileWidth - 24;
        const int width = std::clamp(full * percent / 100, 4, full);
        lv_obj_set_width(slot.barFill, width);

        if (!slot.inProgress)
        {
            slot.inProgress = true;
            StyleTile(slot);
        }
    }

    void CompanionScreen::ClearTileProgress(int tileIndex)
    {
        if (!started_ || tileIndex < 0 || tileIndex >= tileCount_)
        {
            return;
        }

        DisplayLock lock;
        TileSlot& slot = tiles_[tileIndex];
        if (slot.inProgress)
        {
            slot.inProgress = false;
            StyleTile(slot);
        }
    }

    void CompanionScreen::SetTileEnabled(int tileIndex, bool enabled)
    {
        if (!started_ || tileIndex < 0 || tileIndex >= tileCount_)
        {
            return;
        }

        DisplayLock lock;
        tiles_[tileIndex].disabled = !enabled;
        StyleTile(tiles_[tileIndex]);
    }

    void CompanionScreen::SetSelectedTile(int tileIndex)
    {
        if (!started_ || tileIndex == selectedTile_)
        {
            return;
        }

        DisplayLock lock;
        const int previous = selectedTile_;
        selectedTile_ = tileIndex;

        // Deux tuiles changent d'aspect : l'ancienne active et la nouvelle.
        for (const int index : {previous, tileIndex})
        {
            if (index >= 0 && index < tileCount_)
            {
                StyleTile(tiles_[index]);
            }
        }
    }

    void CompanionScreen::OnTileClicked(lv_event_t* event)
    {
        // On est ici dans la tâche de LVGL, verrou DÉJÀ pris : on peut toucher aux objets
        // LVGL directement, mais il ne faut surtout pas reprendre le verrou ni calculer.
        auto* slot = static_cast<TileSlot*>(lv_event_get_user_data(event));
        CompanionScreen* screen = slot->screen;
        if (screen->tileHandler_ == nullptr)
        {
            return;
        }

        // Les tuiles se grisent tout de suite : le doigt voit que l'appui est pris en compte,
        // et un second appui pendant le calcul est impossible.
        screen->ApplyBusy(true);

        // La demande n'a pas pu être déposée : on réactive les tuiles, sinon elles
        // resteraient grisées pour toujours (personne n'appellerait SetBusy(false)).
        if (!screen->tileHandler_(slot->index))
        {
            screen->ApplyBusy(false);
        }
    }

    void CompanionScreen::ApplyBusy(bool busy)
    {
        // On ne redessine que si l'état change vraiment (SetBusy(true) peut arriver deux fois
        // de suite : à l'appui sur la tuile, puis au début du traitement).
        if (busy == busy_)
        {
            return;
        }

        busy_ = busy;
        for (int i = 0; i < tileCount_; i++)
        {
            StyleTile(tiles_[i]);
        }

        // La légende : « Je réfléchis... » pendant le calcul, puis celle demandée par ShowCaption.
        lv_label_set_text(captionLabel_, busy ? kThinkingText : caption_.c_str());

        // Le visage : « réflexion » pendant le calcul, puis l'expression demandée par SetFace,
        // ou la scène météo si la phrase affichée est une réponse de météo.
        UpdateScene();
    }

    uint32_t CompanionScreen::AnimationFrames()
    {
        // Les deux yeux sont animés : deux appels par image.
        return animationCalls.load() / 2;
    }

    void CompanionScreen::SetBusy(bool busy)
    {
        if (!started_)
        {
            return;
        }

        DisplayLock lock;
        ApplyBusy(busy);
    }

    // -----------------------------------------------------------------------
    // L'écran de visée
    // -----------------------------------------------------------------------
    void CompanionScreen::CreateViewfinder()
    {
        // Les points de l'image : 320 x 320 x 2 octets = 200 Ko, en PSRAM.
        // Format « RGB565 », celui de l'écran : LVGL n'a aucune conversion à faire.
        viewfinderPixels_ = static_cast<uint16_t*>(
            heap_caps_calloc(kViewSize * kViewSize, sizeof(uint16_t), MALLOC_CAP_SPIRAM));
        if (viewfinderPixels_ == nullptr)
        {
            ESP_LOGE(TAG, "Plus de memoire pour l'ecran de visee");
            return;
        }

        viewDescription.header.magic = LV_IMAGE_HEADER_MAGIC;
        viewDescription.header.cf = LV_COLOR_FORMAT_RGB565;
        viewDescription.header.w = kViewSize;
        viewDescription.header.h = kViewSize;
        viewDescription.header.stride = kViewSize * 2;   // octets par ligne
        viewDescription.data_size = kViewSize * kViewSize * 2;
        viewDescription.data = reinterpret_cast<const uint8_t*>(viewfinderPixels_);

        // Le panneau : un rectangle opaque de la taille de l'écran, posé PAR-DESSUS tout le
        // reste (il est créé en dernier). Tant qu'il est visible, les tuiles sont inaccessibles.
        viewfinder_ = CreateBox(lv_screen_active(), kColorBackground, 0);
        lv_obj_set_size(viewfinder_, kScreenWidth, kScreenHeight);
        lv_obj_set_pos(viewfinder_, 0, 0);
        // Il capte le doigt : un appui hors des boutons ne doit pas atteindre les tuiles dessous.
        lv_obj_add_flag(viewfinder_, LV_OBJ_FLAG_CLICKABLE);

        // Le titre.
        lv_obj_t* title = CreateLabel(viewfinder_, fontTitle, kColorText, "Montre-moi le code QR");
        lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 11);

        // L'image.
        viewfinderImage_ = lv_image_create(viewfinder_);
        lv_image_set_src(viewfinderImage_, &viewDescription);
        lv_obj_set_pos(viewfinderImage_, 0, kViewTop);

        // Le texte sous l'image.
        viewfinderLabel_ = CreateLabel(viewfinder_, fontSmall, kColorMuted, "");
        lv_label_set_long_mode(viewfinderLabel_, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_width(viewfinderLabel_, 300);
        lv_obj_set_style_text_align(viewfinderLabel_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(viewfinderLabel_, LV_ALIGN_TOP_MID, 0, kViewTop + kViewSize + 8);

        // Les deux boutons du bas : « Annuler » à gauche, « Oublier » à droite.
        struct ButtonSpec
        {
            const char* text;
            uint32_t color;
            lv_align_t align;
            int x;
            lv_event_cb_t handler;
        };
        const ButtonSpec buttons[] = {
            {"Annuler", kColorTile, LV_ALIGN_BOTTOM_LEFT, kMargin, OnCancelClicked},
            {"Oublier", kColorDanger, LV_ALIGN_BOTTOM_RIGHT, -kMargin, OnForgetClicked},
        };
        for (const ButtonSpec& spec : buttons)
        {
            lv_obj_t* button = lv_button_create(viewfinder_);
            lv_obj_remove_style_all(button);
            lv_obj_set_size(button, 142, 44);
            lv_obj_align(button, spec.align, spec.x, -10);
            lv_obj_set_style_radius(button, 14, 0);
            lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(button, lv_color_hex(spec.color), 0);
            lv_obj_set_style_bg_color(button, lv_color_hex(kColorTilePressed), LV_STATE_PRESSED);
            lv_obj_t* text = CreateLabel(button, fontTitle, kColorText, spec.text);
            lv_obj_center(text);
            lv_obj_add_event_cb(button, spec.handler, LV_EVENT_CLICKED, this);
        }
    }

    void CompanionScreen::OnCancelClicked(lv_event_t* event)
    {
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        if (screen->cancelHandler_ != nullptr)
        {
            screen->cancelHandler_(screen->cancelIndex_);
        }
    }

    void CompanionScreen::OnForgetClicked(lv_event_t* event)
    {
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        if (screen->cancelHandler_ != nullptr)
        {
            screen->cancelHandler_(screen->forgetIndex_);
        }
    }

    void CompanionScreen::ShowViewfinder(const uint8_t* gray, int width, int height, const std::string& text,
                                         TileHandler handler, int cancelIndex, int forgetIndex)
    {
        if (!started_ || gray == nullptr || width < kViewSize || height < kViewSize)
        {
            return;
        }

        DisplayLock lock;
        cancelHandler_ = handler;
        cancelIndex_ = cancelIndex;
        forgetIndex_ = forgetIndex;
        if (viewfinder_ == nullptr)
        {
            CreateViewfinder();
            if (viewfinder_ == nullptr)
            {
                return;
            }
        }

        // Recopie du carré central, en convertissant chaque gris (8 bits) en RGB565 :
        // le même niveau sur les trois couleurs, réduit à 5, 6 et 5 bits.
        //
        // Écran retourné : la caméra, fixée au boîtier, est elle aussi tête en bas, et son
        // image arriverait à l'envers. On la remet à l'endroit en rangeant les points dans
        // l'ordre inverse (le premier devient le dernier : c'est un demi-tour).
        const int left = (width - kViewSize) / 2;
        const int top = (height - kViewSize) / 2;
        const bool flipped = flipped_;
        for (int y = 0; y < kViewSize; y++)
        {
            const uint8_t* source = gray + static_cast<size_t>(top + y) * width + left;
            const int row = flipped ? kViewSize - 1 - y : y;
            uint16_t* destination = viewfinderPixels_ + static_cast<size_t>(row) * kViewSize;
            for (int x = 0; x < kViewSize; x++)
            {
                const uint16_t g = source[x];
                destination[flipped ? kViewSize - 1 - x : x] =
                    static_cast<uint16_t>(((g >> 3) << 11) | ((g >> 2) << 5) | (g >> 3));
            }
        }

        lv_label_set_text(viewfinderLabel_, text.c_str());
        lv_obj_set_hidden(viewfinder_, false);
        UpdateScene();   // la scène météo se met en pause ou reprend
        // Les points ont changé sans que LVGL le sache : lui dire de redessiner l'image.
        lv_obj_invalidate(viewfinderImage_);
    }

    void CompanionScreen::SetViewfinderText(const std::string& text)
    {
        if (!started_ || viewfinder_ == nullptr)
        {
            return;
        }

        DisplayLock lock;
        lv_label_set_text(viewfinderLabel_, text.c_str());
    }

    void CompanionScreen::HideViewfinder()
    {
        if (!started_ || viewfinder_ == nullptr)
        {
            return;
        }

        DisplayLock lock;
        lv_obj_set_hidden(viewfinder_, true);
        UpdateScene();   // la scène météo se met en pause ou reprend
    }

    // -----------------------------------------------------------------------
    // L'horloge de veille
    // -----------------------------------------------------------------------
    namespace {
        // --- Le cadran de l'horloge analogique ---
        constexpr int kDialCenterX = kScreenWidth / 2;   // 160
        constexpr int kDialCenterY = 176;                // avec une citation dessous
        constexpr int kDialCenterAloneY = 256;           // sans citation : au milieu de ce qui reste
        constexpr int kDialRadius = 124;                 // le disque fait 248 points de large
        constexpr int kMarkOuter = 115;                  // les repères vont de ce rayon...
        constexpr int kMarkInnerLong = 96;               // ... à celui-ci pour 12, 3, 6 et 9 heures
        constexpr int kMarkInnerShort = 104;             // ... et à celui-ci pour les autres heures

        // Les aiguilles, dans l'ordre heures, minutes, secondes.
        constexpr int kHandLength[3] = {62, 94, 105};    // du centre à la pointe
        constexpr int kHandTail[3] = {0, 0, 20};         // ce qui dépasse derrière le centre (la trotteuse)

        // --- L'heure en chiffres : la hauteur de son milieu ---
        constexpr int kTimeCenterY = 122;                // avec une citation dessous
        constexpr int kTimeCenterAloneY = 236;           // sans citation

        // --- La ligne du haut : la date à gauche, l'ambiance de la pièce à droite ---
        constexpr int kIdleTopY = 14;
        constexpr int kIdleTopMargin = 16;

        // --- La citation, centrée dans l'espace qui reste sous l'horloge ---
        constexpr int kQuoteWidth = 276;                 // largeur d'une ligne de texte
        constexpr int kQuoteLineSpace = 3;               // interligne ajouté à la hauteur de la police
        constexpr int kQuoteTopAnalog = kDialCenterY + kDialRadius + 12;
        constexpr int kQuoteBottomAnalog = kScreenHeight - 10;
        constexpr int kQuoteTopDigital = 190;
        constexpr int kQuoteBottomDigital = kScreenHeight - 16;
        // La place la plus petite des deux aspects : une citation gardée doit y tenir.
        constexpr int kQuoteMaxHeight = kQuoteBottomAnalog - kQuoteTopAnalog;
        constexpr int kHandWidth[3] = {7, 5, 2};
        constexpr uint32_t kHandColor[3] = {kColorText, kColorText, kColorSelected};   // trotteuse ambre

        // Les couleurs de l'horloge. Elle en a deux jeux :
        //   - le jeu NORMAL, celui du reste de l'interface ;
        //   - le jeu VIF, pour l'écran atténué : à 4 % de luminosité les gris se noient
        //     dans le noir, alors que des couleurs saturées (« fluo ») sur fond noir
        //     restent lisibles.
        struct IdlePalette
        {
            uint32_t background;   // le fond du panneau
            uint32_t time;         // l'heure en chiffres
            uint32_t dial;         // le disque du cadran
            uint32_t markMajor;    // les repères de 12, 3, 6 et 9 heures
            uint32_t markMinor;    // les huit autres
            uint32_t hands[3];     // les aiguilles : heures, minutes, secondes
            uint32_t hub;          // le moyeu
            uint32_t date;         // la date
            uint32_t detail;       // la température et l'humidité
            uint32_t icons;        // leurs deux icônes
        };

        constexpr IdlePalette kIdleNormal = {
            kColorBackground, kColorText, kColorCard, kColorMuted, kColorDisabled,
            {kHandColor[0], kHandColor[1], kHandColor[2]}, kColorSelected, kColorMuted, kColorMuted, kColorAccent,
        };

        constexpr uint32_t kNeonGreen = 0x39FF14;
        constexpr uint32_t kNeonCyan = 0x00E5FF;
        constexpr uint32_t kNeonPink = 0xFF2D95;
        constexpr uint32_t kNeonYellow = 0xFFE600;
        constexpr IdlePalette kIdleVivid = {
            0x000000, kNeonGreen, 0x000000, kNeonCyan, kNeonCyan,
            {kNeonGreen, kNeonGreen, kNeonPink}, kNeonPink, kNeonCyan, kNeonYellow, kNeonYellow,
        };

        // Délai accordé au second appui. Plus court, le double appui devient difficile ;
        // plus long, l'horloge tarde à se refermer après un appui simple.
        constexpr uint32_t kDoubleTapMs = 350;

        // Les aiguilles sont recalculées quatre fois par seconde, mais redessinées seulement
        // quand la seconde change : la trotteuse ne saute ainsi jamais un cran.
        constexpr uint32_t kHandsPeriodMs = 250;

        constexpr float kPi = 3.14159265f;

        // Les points des lignes. LVGL ne les copie pas : il garde l'adresse du tableau, qui
        // doit donc vivre aussi longtemps que la ligne (d'où ces tableaux hors des fonctions).
        lv_point_precise_t markPoints[12][2];
        lv_point_precise_t handPoints[3][2];

        // Le point situé à « radius » du centre du cadran, dans la direction « degrees ».
        // 0 degré = midi, et l'angle tourne comme les aiguilles : 90 = 3 heures.
        // (sin pour x et -cos pour y, parce que l'axe y de l'écran descend.)
        // Les coordonnées sont celles de la boîte du cadran : large comme l'écran, haute
        // comme le disque, dont le centre est donc à « kDialRadius » du haut.
        lv_point_precise_t DialPoint(float degrees, float radius)
        {
            const float radians = degrees * kPi / 180.0f;
            lv_point_precise_t point;
            point.x = static_cast<lv_value_precise_t>(kDialCenterX + radius * sinf(radians));
            point.y = static_cast<lv_value_precise_t>(kDialRadius - radius * cosf(radians));
            return point;
        }

        // Le texte affiché pour une citation : entre guillemets français. L'espace qui
        // suit « et précède » est INSÉCABLE (U+00A0) : un guillemet ne reste jamais seul
        // en bout de ligne.
        std::string QuoteText(const std::string& quote)
        {
            return "\xC2\xAB\xC2\xA0" + quote + "\xC2\xA0\xC2\xBB";
        }

        // La hauteur que prend un texte écrit avec la police et la largeur de la citation.
        // LVGL fait ici le même découpage en lignes que pour l'afficher.
        int QuoteHeight(const std::string& text)
        {
            lv_point_t size = {0, 0};
            lv_text_get_size(&size, text.c_str(), fontComment, 0, kQuoteLineSpace, kQuoteWidth, LV_TEXT_FLAG_NONE);
            return size.y;
        }

        // true si la police sait dessiner ce caractère. Elle ne contient que l'alphabet
        // latin, ses accents et la ponctuation : une lettre grecque ou un idéogramme
        // s'afficherait sous la forme d'un rectangle vide.
        bool InFont(uint32_t letter)
        {
            return (letter >= 0x20 && letter < 0x250) ||     // latin, accents (é, ç, œ…)
                   (letter >= 0x2010 && letter <= 0x203A) || // tirets, apostrophe et guillemets courbes, « … »
                   letter == 0x20AC;                         // €
        }

        // Lit le caractère qui commence à "position" dans un texte en UTF-8, et avance
        // "position" jusqu'au suivant. En UTF-8 un caractère occupe un à quatre octets : le
        // premier dit combien (0xxxxxxx : un seul ; 110xxxxx : deux ; 1110xxxx : trois ;
        // 11110xxx : quatre), les suivants commencent tous par 10 et portent six bits chacun.
        // Rend 0 pour une suite d'octets mal formée.
        uint32_t NextCodePoint(const std::string& text, size_t& position)
        {
            const auto first = static_cast<uint8_t>(text[position++]);
            int following = 0;
            uint32_t code = first;
            if (first >= 0xF0)
            {
                following = 3;
                code = first & 0x07;
            }
            else if (first >= 0xE0)
            {
                following = 2;
                code = first & 0x0F;
            }
            else if (first >= 0xC0)
            {
                following = 1;
                code = first & 0x1F;
            }
            else if (first >= 0x80)
            {
                return 0;   // un octet « de suite » en première position
            }

            for (int i = 0; i < following; i++)
            {
                if (position >= text.size() || (static_cast<uint8_t>(text[position]) & 0xC0) != 0x80)
                {
                    return 0;
                }

                code = (code << 6) | (static_cast<uint8_t>(text[position++]) & 0x3F);
            }

            return code;
        }

        // Crée une ligne à bouts ronds, posée en (0, 0) de son parent : ses points
        // s'expriment donc dans les coordonnées de celui-ci.
        lv_obj_t* CreateLine(lv_obj_t* parent, uint32_t color, int width)
        {
            lv_obj_t* line = lv_line_create(parent);
            lv_obj_set_pos(line, 0, 0);
            lv_obj_set_style_line_color(line, lv_color_hex(color), 0);
            lv_obj_set_style_line_width(line, width, 0);
            lv_obj_set_style_line_rounded(line, true, 0);
            return line;
        }
    }

    void CompanionScreen::CreateIdleClock()
    {
        // Même principe que l'écran de visée : un panneau opaque de la taille de l'écran,
        // posé par-dessus tout le reste. Il capte le doigt, où qu'il se pose : le cadran et
        // les aiguilles ne sont pas « cliquables », l'appui traverse jusqu'au panneau.
        idleClock_ = CreateBox(lv_screen_active(), kColorBackground, 0);
        lv_obj_set_size(idleClock_, kScreenWidth, kScreenHeight);
        lv_obj_set_pos(idleClock_, 0, 0);
        lv_obj_add_flag(idleClock_, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(idleClock_, OnIdleClockClicked, LV_EVENT_CLICKED, this);

        // --- Aspect numérique : l'heure, en très gros ---
        idleTime_ = CreateLabel(idleClock_, fontClock, kColorText, "");

        // --- Aspect analogique. Le cadran, ses repères et ses aiguilles sont posés dans une
        // boîte invisible, large comme l'écran et haute comme le disque : pour montrer,
        // cacher ou déplacer toute l'horloge, il suffit d'agir sur la boîte.
        idleDialBox_ = CreateBox(idleClock_, kColorBackground, 0);
        lv_obj_set_style_bg_opa(idleDialBox_, LV_OPA_TRANSP, 0);
        lv_obj_set_size(idleDialBox_, kScreenWidth, 2 * kDialRadius);
        lv_obj_set_pos(idleDialBox_, 0, kDialCenterY - kDialRadius);

        // Le cadran : un disque de la couleur de la carte.
        idleDial_ = CreateBox(idleDialBox_, kColorCard, LV_RADIUS_CIRCLE);
        lv_obj_set_size(idleDial_, 2 * kDialRadius, 2 * kDialRadius);
        lv_obj_set_pos(idleDial_, kDialCenterX - kDialRadius, 0);

        // Les douze repères des heures : un trait tous les 30 degrés, plus long et plus
        // clair pour 12, 3, 6 et 9 heures.
        for (int hour = 0; hour < 12; hour++)
        {
            const bool major = hour % 3 == 0;
            markPoints[hour][0] = DialPoint(hour * 30.0f, major ? kMarkInnerLong : kMarkInnerShort);
            markPoints[hour][1] = DialPoint(hour * 30.0f, kMarkOuter);
            idleMarks_[hour] = CreateLine(idleDialBox_, major ? kColorMuted : kColorDisabled, major ? 4 : 2);
            lv_line_set_points(idleMarks_[hour], markPoints[hour], 2);
        }

        // Les aiguilles, de la plus basse à la plus haute : heures, minutes, puis la
        // trotteuse par-dessus. Leurs points sont calculés par MoveHands().
        for (int hand = 0; hand < 3; hand++)
        {
            idleHands_[hand] = CreateLine(idleDialBox_, kHandColor[hand], kHandWidth[hand]);
        }

        // Le moyeu : un petit disque ambre qui cache la jonction des aiguilles.
        idleHub_ = CreateBox(idleDialBox_, kColorSelected, LV_RADIUS_CIRCLE);
        lv_obj_set_size(idleHub_, 12, 12);
        lv_obj_set_pos(idleHub_, kDialCenterX - 6, kDialRadius - 6);

        // --- Communs aux deux aspects. En haut à gauche, la date. ---
        idleDate_ = CreateLabel(idleClock_, fontLabel, kColorMuted, "");
        lv_obj_set_pos(idleDate_, kIdleTopMargin, kIdleTopY);

        // En haut à droite, l'ambiance : [thermomètre] 24°  [goutte] 34 %. Ces quatre objets
        // sont rangés par une boîte « flex » (≈ un StackPanel horizontal) : elle les met en
        // ligne, centrés en hauteur, et prend leur largeur. Alignée sur le bord droit, elle
        // se replace seule quand une valeur change de largeur.
        idleAmbiance_ = CreateBox(idleClock_, kColorBackground, 0);
        lv_obj_set_style_bg_opa(idleAmbiance_, LV_OPA_TRANSP, 0);
        lv_obj_set_size(idleAmbiance_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(idleAmbiance_, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(idleAmbiance_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(idleAmbiance_, 4, 0);   // entre une icône et sa valeur
        idleIcons_[0] = CreateIcon(idleAmbiance_, iconThermometer, kColorAccent);
        idleTemperature_ = CreateLabel(idleAmbiance_, fontLabel, kColorMuted, "");
        idleIcons_[1] = CreateIcon(idleAmbiance_, iconDroplet, kColorAccent);
        lv_obj_set_style_margin_left(idleIcons_[1], 8, 0);  // un peu d'air entre les deux mesures
        idleHumidity_ = CreateLabel(idleAmbiance_, fontLabel, kColorMuted, "");
        lv_obj_align(idleAmbiance_, LV_ALIGN_TOP_RIGHT, -kIdleTopMargin, kIdleTopY);

        // Sous l'horloge, la citation : un texte centré qui passe à la ligne tout seul.
        idleQuote_ = CreateLabel(idleClock_, fontComment, kColorMuted, "");
        lv_obj_set_width(idleQuote_, kQuoteWidth);
        lv_label_set_long_mode(idleQuote_, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_align(idleQuote_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_line_space(idleQuote_, kQuoteLineSpace, 0);

        // La minuterie des aiguilles (≈ un System.Threading.Timer, mais exécuté par la tâche
        // de LVGL, donc sans souci de verrou). Elle est créée à l'arrêt.
        idleHandsTimer_ = lv_timer_create(OnIdleHandsTimer, kHandsPeriodMs, this);
        lv_timer_pause(idleHandsTimer_);

        // L'horloge peut naître alors que l'écran est déjà atténué (l'heure arrive tard).
        ApplyIdlePalette(standby_);
    }

    void CompanionScreen::ApplyIdlePalette(bool vivid)
    {
        if (idleClock_ == nullptr)
        {
            return;   // l'horloge n'existe pas encore : elle prendra ses couleurs à sa création
        }

        const IdlePalette& palette = vivid ? kIdleVivid : kIdleNormal;
        lv_obj_set_style_bg_color(idleClock_, lv_color_hex(palette.background), 0);
        lv_obj_set_style_text_color(idleTime_, lv_color_hex(palette.time), 0);
        lv_obj_set_style_bg_color(idleDial_, lv_color_hex(palette.dial), 0);
        for (int hour = 0; hour < 12; hour++)
        {
            const uint32_t color = hour % 3 == 0 ? palette.markMajor : palette.markMinor;
            lv_obj_set_style_line_color(idleMarks_[hour], lv_color_hex(color), 0);
        }

        for (int hand = 0; hand < 3; hand++)
        {
            lv_obj_set_style_line_color(idleHands_[hand], lv_color_hex(palette.hands[hand]), 0);
        }

        lv_obj_set_style_bg_color(idleHub_, lv_color_hex(palette.hub), 0);
        lv_obj_set_style_text_color(idleDate_, lv_color_hex(palette.date), 0);
        lv_obj_set_style_text_color(idleTemperature_, lv_color_hex(palette.detail), 0);
        lv_obj_set_style_text_color(idleHumidity_, lv_color_hex(palette.detail), 0);
        for (lv_obj_t* icon : idleIcons_)
        {
            lv_obj_set_style_image_recolor(icon, lv_color_hex(palette.icons), 0);
        }

        // Écran atténué : pas de citation, elle serait illisible.
        idleVivid_ = vivid;
        lv_obj_set_hidden(idleQuote_, !idleHasQuote_ || idleVivid_);
    }

    void CompanionScreen::ApplyIdleMode()
    {
        const bool analog = idleAnalog_;
        const bool quote = idleHasQuote_;

        // On montre l'heure en chiffres ou le cadran (sa boîte porte aussi repères et aiguilles).
        lv_obj_set_hidden(idleTime_, analog);
        lv_obj_set_hidden(idleDialBox_, !analog);

        // L'horloge monte pour laisser la place à la citation ; seule, elle reste au milieu.
        // (LV_ALIGN_CENTER compte depuis le milieu de l'écran, d'où la soustraction.)
        lv_obj_set_y(idleDialBox_, (quote ? kDialCenterY : kDialCenterAloneY) - kDialRadius);
        lv_obj_align(idleTime_, LV_ALIGN_CENTER, 0, (quote ? kTimeCenterY : kTimeCenterAloneY) - kScreenHeight / 2);

        // La citation, centrée en hauteur dans la place qui reste sous l'horloge.
        if (quote)
        {
            const int top = analog ? kQuoteTopAnalog : kQuoteTopDigital;
            const int bottom = analog ? kQuoteBottomAnalog : kQuoteBottomDigital;
            const int height = QuoteHeight(lv_label_get_text(idleQuote_));
            lv_obj_set_pos(idleQuote_, (kScreenWidth - kQuoteWidth) / 2, top + std::max(0, (bottom - top - height) / 2));
        }

        lv_obj_set_hidden(idleQuote_, !quote || idleVivid_);

        // Les aiguilles n'avancent que si on les voit.
        if (analog)
        {
            idleShownSecond_ = -1;   // force le prochain dessin
            MoveHands();
            lv_timer_resume(idleHandsTimer_);
        }
        else
        {
            lv_timer_pause(idleHandsTimer_);
        }
    }

    void CompanionScreen::MoveHands()
    {
        // L'heure qu'il est : celle qu'on nous a donnée, plus le temps passé depuis
        // (lv_tick_elaps rend des millisecondes). 86 400 = le nombre de secondes d'un jour.
        const int now = (idleBaseSeconds_ + static_cast<int>(lv_tick_elaps(idleBaseTick_) / 1000)) % 86400;
        if (now == idleShownSecond_)
        {
            return;   // la seconde n'a pas changé : rien à redessiner
        }

        idleShownSecond_ = now;
        const int seconds = now % 60;
        const int minutes = (now / 60) % 60;
        const int hours = (now / 3600) % 12;

        // Un tour = 360 degrés. La trotteuse fait 6 degrés par seconde ; l'aiguille des
        // minutes 6 degrés par minute, plus un petit peu à chaque seconde ; celle des heures
        // 30 degrés par heure, plus un demi-degré par minute. Sans ces « petits plus », les
        // aiguilles sauteraient d'un cran au lieu de glisser.
        const float angles[3] = {
            hours * 30.0f + minutes * 0.5f,
            minutes * 6.0f + seconds * 0.1f,
            seconds * 6.0f,
        };

        for (int hand = 0; hand < 3; hand++)
        {
            // Du bout arrière (à l'opposé de la pointe : angle + 180) à la pointe.
            handPoints[hand][0] = DialPoint(angles[hand] + 180.0f, kHandTail[hand]);
            handPoints[hand][1] = DialPoint(angles[hand], kHandLength[hand]);
            lv_line_set_points(idleHands_[hand], handPoints[hand], 2);
        }
    }

    void CompanionScreen::OnIdleHandsTimer(lv_timer_t* timer)
    {
        // Tâche LVGL, verrou déjà pris.
        static_cast<CompanionScreen*>(lv_timer_get_user_data(timer))->MoveHands();
    }

    void CompanionScreen::OnIdleClockClicked(lv_event_t* event)
    {
        // Tâche LVGL, verrou déjà pris. Un appui ne dit pas encore s'il est simple ou
        // double : on arme une minuterie d'un tiers de seconde.
        //   - un second appui arrive avant qu'elle sonne : c'est un double appui, on change d'aspect ;
        //   - elle sonne : c'était un appui simple, OnIdleTapTimeout referme l'horloge.
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        if (screen->idleTapTimer_ != nullptr)
        {
            lv_timer_delete(screen->idleTapTimer_);
            screen->idleTapTimer_ = nullptr;
            screen->idleAnalog_ = !screen->idleAnalog_;
            screen->ApplyIdleMode();
            return;
        }

        screen->idleTapTimer_ = lv_timer_create(OnIdleTapTimeout, kDoubleTapMs, screen);
        lv_timer_set_repeat_count(screen->idleTapTimer_, 1);   // une seule sonnerie, puis LVGL la supprime
    }

    void CompanionScreen::OnIdleTapTimeout(lv_timer_t* timer)
    {
        // Pas de second appui : on referme l'horloge ici même, pour que l'écran réagisse
        // sans attendre la tâche du LLM, puis on la prévient.
        auto* screen = static_cast<CompanionScreen*>(lv_timer_get_user_data(timer));
        screen->idleTapTimer_ = nullptr;   // LVGL supprime la minuterie après cette sonnerie
        lv_timer_pause(screen->idleHandsTimer_);
        lv_obj_set_hidden(screen->idleClock_, true);
        if (screen->idleHandler_ != nullptr)
        {
            screen->idleHandler_(screen->idleIndex_);
        }
    }

    bool CompanionScreen::QuoteFits(const std::string& quote)
    {
        if (!started_ || quote.empty())
        {
            return false;
        }

        // Chaque caractère doit être dans la police.
        size_t position = 0;
        while (position < quote.size())
        {
            if (!InFont(NextCodePoint(quote, position)))
            {
                return false;
            }
        }

        // La mesure se sert de la police : comme tout appel à LVGL, sous le verrou de l'écran.
        DisplayLock lock;
        return QuoteHeight(QuoteText(quote)) <= kQuoteMaxHeight;
    }

    void CompanionScreen::ShowIdleClock(const std::string& time, const std::string& date, const std::string& temperature,
                                        const std::string& humidity, const std::string& quote, int secondsOfDay,
                                        TileHandler handler, int index)
    {
        if (!started_)
        {
            return;
        }

        DisplayLock lock;
        idleHandler_ = handler;
        idleIndex_ = index;
        if (idleClock_ == nullptr)
        {
            CreateIdleClock();
        }

        lv_label_set_text(idleTime_, time.c_str());
        lv_label_set_text(idleDate_, date.c_str());

        // L'ambiance : cachée d'un bloc si le capteur n'a rien donné.
        lv_label_set_text(idleTemperature_, temperature.c_str());
        lv_label_set_text(idleHumidity_, humidity.c_str());
        lv_obj_set_hidden(idleAmbiance_, temperature.empty() && humidity.empty());

        idleHasQuote_ = !quote.empty();
        lv_label_set_text(idleQuote_, idleHasQuote_ ? QuoteText(quote).c_str() : "");

        // On remet les aiguilles à l'heure : entre deux appels, l'écran compte seul.
        idleBaseSeconds_ = secondsOfDay < 0 ? 0 : secondsOfDay;
        idleBaseTick_ = lv_tick_get();
        ApplyIdleMode();

        // L'horloge passe devant les courbes si elles étaient ouvertes.
        lv_obj_move_foreground(idleClock_);
        lv_obj_set_hidden(idleClock_, false);
        UpdateScene();   // la scène météo se met en pause ou reprend

        // Écran atténué : le voile qui capte le doigt doit rester devant l'horloge.
        if (standby_ && standbyCover_ != nullptr)
        {
            lv_obj_move_foreground(standbyCover_);
        }
    }

    void CompanionScreen::SetIdleClockAnalog(bool analog)
    {
        idleAnalog_ = analog;
        if (!started_ || idleClock_ == nullptr)
        {
            return;   // l'horloge n'existe pas encore : l'aspect sera appliqué à sa création
        }

        DisplayLock lock;
        ApplyIdleMode();
        if (lv_obj_has_flag(idleClock_, LV_OBJ_FLAG_HIDDEN))
        {
            lv_timer_pause(idleHandsTimer_);   // horloge fermée : les aiguilles restent à l'arrêt
        }
    }

    void CompanionScreen::HideIdleClock()
    {
        if (!started_ || idleClock_ == nullptr)
        {
            return;
        }

        DisplayLock lock;

        // Un appui était peut-être en attente de son éventuel jumeau : on l'oublie.
        if (idleTapTimer_ != nullptr)
        {
            lv_timer_delete(idleTapTimer_);
            idleTapTimer_ = nullptr;
        }

        lv_timer_pause(idleHandsTimer_);
        lv_obj_set_hidden(idleClock_, true);
        UpdateScene();   // la scène météo se met en pause ou reprend
    }

    // -----------------------------------------------------------------------
    // Les courbes
    // -----------------------------------------------------------------------
    void CompanionScreen::CreateCurves()
    {
        curves_ = CreateBox(lv_screen_active(), kColorBackground, 0);
        lv_obj_set_size(curves_, kScreenWidth, kScreenHeight);
        lv_obj_set_pos(curves_, 0, 0);
        lv_obj_add_flag(curves_, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(curves_, OnCurvesClicked, LV_EVENT_CLICKED, this);

        // --- L'en-tête : le titre à gauche, le bouton de fermeture à droite ---
        curvesTitle_ = CreateLabel(curves_, fontTitle, kColorText, "");
        lv_obj_set_pos(curvesTitle_, kMargin + 4, 12);

        // La croix. Elle est plus petite que celle des autres panneaux (32 points au lieu
        // de 40) pour ne pas mordre sur le titre de la première courbe, juste dessous ; sa
        // zone sensible, elle, déborde de 8 points de chaque côté. Un appui ailleurs dans le
        // panneau le referme aussi.
        lv_obj_t* close = lv_button_create(curves_);
        lv_obj_remove_style_all(close);
        lv_obj_set_size(close, 32, 32);
        lv_obj_align(close, LV_ALIGN_TOP_RIGHT, -kMargin, 6);
        lv_obj_set_style_radius(close, 10, 0);
        lv_obj_set_style_bg_opa(close, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(close, lv_color_hex(kColorTile), 0);
        lv_obj_set_style_bg_color(close, lv_color_hex(kColorTilePressed), LV_STATE_PRESSED);
        lv_obj_set_ext_click_area(close, 8);
        lv_obj_center(CreateIcon(close, iconClose, kColorText));
        // Un appui sur un bouton ne remonte pas à son parent : il lui faut sa propre fonction.
        lv_obj_add_event_cb(close, OnCurvesClicked, LV_EVENT_CLICKED, this);

        for (int i = 0; i < kCurves; i++)
        {
            const int top = kCurveTop + i * kCurveBlock;

            // Le titre de la courbe, dans sa couleur.
            curveCaptions_[i] = CreateLabel(curves_, fontSmall, kCurveColors[i], "");
            lv_obj_set_pos(curveCaptions_[i], kMargin, top);

            // Le graphique : un « lv_chart » de LVGL, en lignes. On lui retire son apparence
            // par défaut pour régler nous-mêmes le fond, le quadrillage et le trait.
            lv_obj_t* chart = lv_chart_create(curves_);
            lv_obj_remove_style_all(chart);
            lv_obj_set_size(chart, kContentWidth, kCurveHeight);
            lv_obj_set_pos(chart, kMargin, top + 22);
            lv_obj_set_style_bg_color(chart, lv_color_hex(kColorCard), 0);
            lv_obj_set_style_bg_opa(chart, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(chart, 10, 0);
            lv_obj_set_style_pad_all(chart, 7, 0);                  // marge entre le bord et le tracé
            lv_obj_remove_flag(chart, LV_OBJ_FLAG_CLICKABLE);       // l'appui traverse jusqu'au panneau
            lv_chart_set_type(chart, LV_CHART_TYPE_LINE);
            lv_chart_set_div_line_count(chart, 3, 0);               // trois lignes horizontales, aucune verticale
            lv_obj_set_style_line_color(chart, lv_color_hex(kColorGrid), LV_PART_MAIN);
            lv_obj_set_style_line_width(chart, 1, LV_PART_MAIN);
            // LV_PART_ITEMS : le tracé lui-même. LV_PART_INDICATOR : les points posés sur
            // chaque mesure ; taille 0 = pas de points, seulement la ligne.
            lv_obj_set_style_line_width(chart, 2, LV_PART_ITEMS);
            lv_obj_set_style_size(chart, 0, 0, LV_PART_INDICATOR);

            curveCharts_[i] = chart;
            curveSeries_[i] = lv_chart_add_series(chart, lv_color_hex(kCurveColors[i]), LV_CHART_AXIS_PRIMARY_Y);
        }

        curvesFootnote_ = CreateLabel(curves_, fontSmall, kColorMuted, "");
        lv_obj_align(curvesFootnote_, LV_ALIGN_BOTTOM_MID, 0, -14);
    }

    void CompanionScreen::OnCurvesClicked(lv_event_t* event)
    {
        // Tâche LVGL, verrou déjà pris.
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        lv_obj_set_hidden(screen->curves_, true);
        if (screen->curvesHandler_ != nullptr)
        {
            screen->curvesHandler_(screen->curvesIndex_);
        }
    }

    void CompanionScreen::ShowCurves(const std::string& title, std::span<const Curve, kCurves> curves,
                                     const std::string& footnote, TileHandler handler, int index)
    {
        if (!started_)
        {
            return;
        }

        DisplayLock lock;
        curvesHandler_ = handler;
        curvesIndex_ = index;
        if (curves_ == nullptr)
        {
            CreateCurves();
        }

        lv_label_set_text(curvesTitle_, title.c_str());
        lv_label_set_text(curvesFootnote_, footnote.c_str());

        for (int i = 0; i < kCurves; i++)
        {
            const Curve& curve = curves[i];
            lv_label_set_text(curveCaptions_[i], curve.caption.c_str());

            // L'échelle : du plus petit au plus grand des points, avec un peu d'air autour
            // pour que la courbe ne colle pas aux bords.
            int32_t low = INT32_MAX;
            int32_t high = INT32_MIN;
            for (const int32_t value : curve.values)
            {
                if (value != kNoValue)
                {
                    low = std::min(low, value);
                    high = std::max(high, value);
                }
            }

            auto* series = static_cast<lv_chart_series_t*>(curveSeries_[i]);
            lv_obj_t* chart = curveCharts_[i];
            if (low > high || curve.values.size() < 2)
            {
                // Rien à tracer (aucune mesure, ou une seule) : graphique vide.
                lv_chart_set_point_count(chart, 2);
                lv_chart_set_all_values(chart, series, LV_CHART_POINT_NONE);
            }
            else
            {
                const int32_t margin = std::max<int32_t>((high - low) / 8, 1);
                lv_chart_set_axis_range(chart, LV_CHART_AXIS_PRIMARY_Y, low - margin, high + margin);
                lv_chart_set_point_count(chart, static_cast<uint32_t>(curve.values.size()));
                // LVGL recopie les valeurs dans son propre tableau. kNoValue a la même valeur
                // que LV_CHART_POINT_NONE : un trou dans la courbe.
                lv_chart_set_series_values(chart, series, curve.values.data(), curve.values.size());
            }

            lv_chart_refresh(chart);
        }

        lv_obj_move_foreground(curves_);
        lv_obj_set_hidden(curves_, false);
        UpdateScene();   // la scène météo se met en pause ou reprend
    }

    void CompanionScreen::HideCurves()
    {
        if (!started_ || curves_ == nullptr)
        {
            return;
        }

        DisplayLock lock;
        lv_obj_set_hidden(curves_, true);
        UpdateScene();   // la scène météo se met en pause ou reprend
    }

    // -----------------------------------------------------------------------
    // Les prévisions
    // -----------------------------------------------------------------------
    namespace {
        // La mise en page, en points d'écran, de haut en bas : l'en-tête, la carte des
        // prochaines heures, la carte des jours, la ligne du baromètre, le commentaire.
        constexpr int kForecastHeaderY = 10;
        constexpr int kForecastPad = 12;                                  // marge intérieure des cartes
        constexpr int kForecastInner = kContentWidth - 2 * kForecastPad;  // largeur utile d'une carte : 272

        // La carte des prochaines heures. Les hauteurs qui suivent se comptent depuis son bord haut.
        constexpr int kForecastHoursCardY = 58;
        constexpr int kForecastHoursCardHeight = 148;
        constexpr int kForecastCaptionY = 10;                // les deux légendes, en haut de la carte
        constexpr int kForecastChartTop[2] = {32, 96};       // le haut de chaque graphique
        constexpr int kForecastChartHeight[2] = {58, 24};    // température, puis pluie
        constexpr int kForecastHoursY = 126;                 // les heures, sous le second graphique
        constexpr uint32_t kForecastColors[2] = {kColorSelected, kColorAccent};   // ambre, bleu

        // La carte des jours : trois lignes séparées par un filet.
        constexpr int kForecastDaysCardY = 214;
        constexpr int kForecastRowHeight = 36;
        constexpr int kForecastRowsTop = 3;                  // marge au-dessus de la première ligne
        constexpr int kForecastDaysCardHeight = CompanionScreen::kForecastRows * kForecastRowHeight + 2 * kForecastRowsTop;
        constexpr int kForecastTextX = 38;                   // où commencent les mots, après l'icône
        constexpr int kForecastLowRight = 152;               // bord droit de la température la plus basse
        constexpr int kForecastTrackX = 158;                 // la barre de l'écart entre les deux températures
        constexpr int kForecastTrackWidth = 56;
        constexpr int kForecastTrackHeight = 5;
        constexpr int kForecastHighX = 220;                  // la température la plus haute

        // La ligne du baromètre, puis le commentaire, qui occupe ce qui reste jusqu'en bas.
        constexpr int kForecastBarometerY = 336;
        constexpr int kForecastBarometerHeight = 40;
        constexpr int kForecastGap = 8;                      // l'écart entre deux cartes
        constexpr int kForecastBottom = kScreenHeight - 12;  // le commentaire ne descend pas plus bas

        // Crée un graphique vide dans une carte : fond transparent (on voit la carte),
        // pas de points sur le tracé, et autant de lignes de quadrillage que demandé.
        lv_obj_t* CreateChart(lv_obj_t* card, int top, int height, lv_chart_type_t type, int gridLines)
        {
            lv_obj_t* chart = lv_chart_create(card);
            lv_obj_remove_style_all(chart);
            lv_obj_set_size(chart, kForecastInner, height);
            lv_obj_set_pos(chart, kForecastPad, top);
            lv_obj_remove_flag(chart, LV_OBJ_FLAG_CLICKABLE);       // l'appui traverse jusqu'au panneau
            lv_chart_set_type(chart, type);
            lv_chart_set_div_line_count(chart, gridLines, 0);       // lignes horizontales, aucune verticale
            lv_obj_set_style_line_color(chart, lv_color_hex(kColorGrid), LV_PART_MAIN);
            lv_obj_set_style_line_width(chart, 1, LV_PART_MAIN);
            lv_obj_set_style_line_width(chart, 2, LV_PART_ITEMS);   // l'épaisseur d'une courbe
            lv_obj_set_style_size(chart, 0, 0, LV_PART_INDICATOR);  // pas de points sur la courbe
            lv_obj_set_style_pad_column(chart, 3, 0);               // l'écart entre deux barres
            lv_obj_set_style_radius(chart, 2, LV_PART_ITEMS);       // des barres aux coins adoucis
            return chart;
        }

        // Le rang de l'icône d'un mot de météo dans iconWeather. Un mot inconnu donne le nuage.
        int WeatherIconIndex(const std::string& kind)
        {
            static constexpr const char* kWords[6] = {"soleil", "nuages", "pluie", "neige", "orage", "brouillard"};
            for (int i = 0; i < 6; i++)
            {
                if (kind == kWords[i])
                {
                    return i;
                }
            }

            return 1;
        }

        // Une température pour l'écran : « 11° ».
        std::string Degrees(int value)
        {
            return std::to_string(value) + "\xC2\xB0";
        }
    }

    void CompanionScreen::CreateForecast()
    {
        // Un panneau plein écran. Le bouton de l'en-tête le referme ; un appui ailleurs aussi.
        forecast_ = CreateBox(lv_screen_active(), kColorBackground, 0);
        lv_obj_set_size(forecast_, kScreenWidth, kScreenHeight);
        lv_obj_set_pos(forecast_, 0, 0);
        lv_obj_add_flag(forecast_, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(forecast_, OnForecastClicked, LV_EVENT_CLICKED, this);

        // --- L'en-tête : le titre et le lieu à gauche, le bouton de fermeture à droite ---
        lv_obj_t* title = CreateLabel(forecast_, fontTitle, kColorText, "Pr\xC3\xA9visions");
        lv_obj_set_pos(title, kMargin + 4, kForecastHeaderY + 9);
        forecastCity_ = CreateLabel(forecast_, fontSmall, kColorMuted, "");
        // Le lieu se pose à droite du titre, un peu remonté pour que les deux textes,
        // de tailles différentes, reposent sur la même ligne de base.
        lv_obj_align_to(forecastCity_, title, LV_ALIGN_OUT_RIGHT_BOTTOM, 8, -2);

        lv_obj_t* close = lv_button_create(forecast_);
        lv_obj_remove_style_all(close);
        lv_obj_set_size(close, 40, 40);
        lv_obj_align(close, LV_ALIGN_TOP_RIGHT, -kMargin, kForecastHeaderY);
        lv_obj_set_style_radius(close, 12, 0);
        lv_obj_set_style_bg_opa(close, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(close, lv_color_hex(kColorTile), 0);
        lv_obj_set_style_bg_color(close, lv_color_hex(kColorTilePressed), LV_STATE_PRESSED);
        lv_obj_center(CreateIcon(close, iconClose, kColorText));
        // Un appui sur un bouton ne remonte pas à son parent : il lui faut sa propre fonction.
        lv_obj_add_event_cb(close, OnForecastClicked, LV_EVENT_CLICKED, this);

        // --- La carte des prochaines heures : la température en courbe, la pluie en barres ---
        lv_obj_t* hoursCard = CreateBox(forecast_, kColorCard, 16);
        lv_obj_set_size(hoursCard, kContentWidth, kForecastHoursCardHeight);
        lv_obj_set_pos(hoursCard, kMargin, kForecastHoursCardY);

        // Les deux légendes, chacune de la couleur de son tracé : la température à gauche,
        // la pluie à droite (alignée sur le bord droit, quelle que soit sa longueur).
        forecastCaptions_[0] = CreateLabel(hoursCard, fontSmall, kForecastColors[0], "");
        lv_obj_set_pos(forecastCaptions_[0], kForecastPad, kForecastCaptionY);
        forecastCaptions_[1] = CreateLabel(hoursCard, fontSmall, kForecastColors[1], "");
        lv_obj_align(forecastCaptions_[1], LV_ALIGN_TOP_RIGHT, -kForecastPad, kForecastCaptionY);

        // Les deux graphiques partagent la même largeur, donc la même échelle d'heures.
        // La courbe a un quadrillage ; les barres n'en ont pas besoin.
        const lv_chart_type_t types[2] = {LV_CHART_TYPE_LINE, LV_CHART_TYPE_BAR};
        const int gridLines[2] = {3, 0};
        for (int i = 0; i < 2; i++)
        {
            forecastCharts_[i] =
                CreateChart(hoursCard, kForecastChartTop[i], kForecastChartHeight[i], types[i], gridLines[i]);
            forecastSeries_[i] =
                lv_chart_add_series(forecastCharts_[i], lv_color_hex(kForecastColors[i]), LV_CHART_AXIS_PRIMARY_Y);
        }

        // La pluie est une probabilité : son échelle va toujours de 0 à 100.
        lv_chart_set_axis_range(forecastCharts_[1], LV_CHART_AXIS_PRIMARY_Y, 0, 100);

        // Les heures, sous le second graphique. Leur position est réglée par ShowForecast.
        for (lv_obj_t*& hour : forecastHours_)
        {
            hour = CreateLabel(hoursCard, fontSmall, kColorMuted, "");
        }

        // --- La carte des jours ---
        lv_obj_t* daysCard = CreateBox(forecast_, kColorCard, 16);
        lv_obj_set_size(daysCard, kContentWidth, kForecastDaysCardHeight);
        lv_obj_set_pos(daysCard, kMargin, kForecastDaysCardY);

        for (int row = 0; row < kForecastRows; row++)
        {
            // Chaque élément est centré en hauteur sur sa ligne. LVGL sait centrer par rapport
            // au milieu de la carte : on lui donne donc l'écart entre ce milieu et le milieu
            // de la ligne.
            const int rowTop = kForecastRowsTop + row * kForecastRowHeight;
            const int dy = rowTop + kForecastRowHeight / 2 - kForecastDaysCardHeight / 2;

            if (row > 0)
            {
                // Le filet qui sépare deux lignes : il commence sous les mots, pas sous l'icône.
                lv_obj_t* rule = CreateBox(daysCard, kColorGrid, 0);
                lv_obj_set_size(rule, kContentWidth - kForecastTextX - kForecastPad, 1);
                lv_obj_set_pos(rule, kForecastTextX, rowTop);
            }

            forecastIcons_[row] = CreateIcon(daysCard, iconWeather[1], kColorAccent);
            lv_obj_align(forecastIcons_[row], LV_ALIGN_LEFT_MID, kForecastPad, dy);

            forecastDays_[row] = CreateLabel(daysCard, fontLabel, kColorText, "");
            lv_obj_align(forecastDays_[row], LV_ALIGN_LEFT_MID, kForecastTextX, dy);

            // La température la plus basse, discrète, alignée sur son bord droit : elle
            // touche ainsi la barre quelle que soit sa longueur (« 4° » ou « -10° »).
            forecastLows_[row] = CreateLabel(daysCard, fontSmall, kColorMuted, "");
            lv_obj_align(forecastLows_[row], LV_ALIGN_RIGHT_MID, kForecastLowRight - kContentWidth, dy);

            // La barre de l'écart : un fond sur toute la largeur, et une partie colorée dont
            // ShowForecast règle la position et la longueur.
            forecastTracks_[row] = CreateBox(daysCard, kColorTile, kForecastTrackHeight / 2 + 1);
            lv_obj_set_size(forecastTracks_[row], kForecastTrackWidth, kForecastTrackHeight);
            lv_obj_align(forecastTracks_[row], LV_ALIGN_LEFT_MID, kForecastTrackX, dy);
            forecastRanges_[row] = CreateBox(forecastTracks_[row], kColorSelected, kForecastTrackHeight / 2 + 1);

            forecastHighs_[row] = CreateLabel(daysCard, fontSmallBold, kColorText, "");
            lv_obj_align(forecastHighs_[row], LV_ALIGN_LEFT_MID, kForecastHighX, dy);

            forecastRains_[row] = CreateLabel(daysCard, fontSmall, kColorAccent, "");
            lv_obj_align(forecastRains_[row], LV_ALIGN_RIGHT_MID, -kForecastPad, dy);
        }

        // --- La ligne du baromètre : une mesure de la carte, pas une prévision du service ---
        forecastBarometer_ = CreateBox(forecast_, kColorCard, 16);
        lv_obj_set_size(forecastBarometer_, kContentWidth, kForecastBarometerHeight);
        lv_obj_set_pos(forecastBarometer_, kMargin, kForecastBarometerY);
        lv_obj_align(CreateIcon(forecastBarometer_, iconBarometer, kColorAccent), LV_ALIGN_LEFT_MID, kForecastPad, 0);
        lv_obj_align(CreateLabel(forecastBarometer_, fontLabel, kColorText, "Barom\xC3\xA8tre"), LV_ALIGN_LEFT_MID,
                     kForecastTextX, 0);
        // De droite à gauche : le mot de la tendance, sa flèche, la pression. ShowForecast
        // les place, car leur position dépend de la longueur du mot.
        forecastTrend_ = CreateLabel(forecastBarometer_, fontSmallBold, kColorMuted, "");
        forecastTrendIcon_ = CreateIcon(forecastBarometer_, iconArrows[0], kColorMuted);
        forecastPressure_ = CreateLabel(forecastBarometer_, fontSmall, kColorMuted, "");

        // --- Le bas du panneau : le commentaire du modèle (« Demain, de la pluie… ») ---
        // Il peut tenir sur trois lignes : largeur fixe, retour à la ligne automatique,
        // texte centré. ShowForecast le centre en hauteur dans la place qui reste.
        forecastFootnote_ = CreateLabel(forecast_, fontComment, kColorText, "");
        lv_obj_set_width(forecastFootnote_, kContentWidth);
        lv_label_set_long_mode(forecastFootnote_, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(forecastFootnote_, LV_TEXT_ALIGN_CENTER, 0);
    }

    void CompanionScreen::OnForecastClicked(lv_event_t* event)
    {
        // Tâche LVGL, verrou déjà pris.
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        lv_obj_set_hidden(screen->forecast_, true);
        if (screen->forecastHandler_ != nullptr)
        {
            screen->forecastHandler_(screen->forecastIndex_);
        }
    }

    void CompanionScreen::ShowForecast(const std::string& city, const std::string& temperatureCaption,
                                       std::span<const int32_t> temperatures, const std::string& rainCaption,
                                       std::span<const int32_t> rain, std::span<const std::string, kForecastTicks> hours,
                                       std::span<const ForecastRow, kForecastRows> rows,
                                       const ForecastBarometer& barometer, const std::string& footnote,
                                       TileHandler handler, int index)
    {
        if (!started_)
        {
            return;
        }

        DisplayLock lock;
        forecastHandler_ = handler;
        forecastIndex_ = index;
        if (forecast_ == nullptr)
        {
            CreateForecast();
        }

        lv_label_set_text(forecastCity_, city.c_str());
        lv_label_set_text(forecastCaptions_[0], temperatureCaption.c_str());
        lv_label_set_text(forecastCaptions_[1], rainCaption.c_str());

        // La température : l'échelle va du plus petit au plus grand point, avec un peu d'air.
        if (temperatures.size() >= 2)
        {
            int32_t low = INT32_MAX;
            int32_t high = INT32_MIN;
            for (const int32_t value : temperatures)
            {
                low = std::min(low, value);
                high = std::max(high, value);
            }

            const int32_t margin = std::max<int32_t>((high - low) / 8, 1);
            lv_chart_set_axis_range(forecastCharts_[0], LV_CHART_AXIS_PRIMARY_Y, low - margin, high + margin);
            lv_chart_set_point_count(forecastCharts_[0], static_cast<uint32_t>(temperatures.size()));
            lv_chart_set_series_values(forecastCharts_[0], static_cast<lv_chart_series_t*>(forecastSeries_[0]),
                                       temperatures.data(), temperatures.size());
        }

        // La pluie : des barres sur l'échelle fixe 0 à 100.
        if (rain.size() >= 2)
        {
            lv_chart_set_point_count(forecastCharts_[1], static_cast<uint32_t>(rain.size()));
            lv_chart_set_series_values(forecastCharts_[1], static_cast<lv_chart_series_t*>(forecastSeries_[1]),
                                       rain.data(), rain.size());
        }

        lv_chart_refresh(forecastCharts_[0]);
        lv_chart_refresh(forecastCharts_[1]);

        // Les heures : réparties régulièrement sous la largeur des graphiques. La première
        // est alignée à gauche ; les suivantes sont centrées sur leur position.
        for (int i = 0; i < kForecastTicks; i++)
        {
            lv_label_set_text(forecastHours_[i], hours[i].c_str());
            lv_obj_update_layout(forecastHours_[i]);   // pour connaître la largeur du texte
            const int x = kForecastPad + kForecastInner * i / kForecastTicks;
            const int shift = i == 0 ? 0 : lv_obj_get_width(forecastHours_[i]) / 2;
            lv_obj_set_pos(forecastHours_[i], x - shift, kForecastHoursY);
        }

        // Les jours. Les barres partagent une même échelle, de la température la plus basse
        // des trois jours à la plus haute : on compare ainsi les jours d'un coup d'œil.
        int coldest = INT32_MAX;
        int warmest = INT32_MIN;
        for (const ForecastRow& row : rows)
        {
            if (!row.day.empty())
            {
                coldest = std::min(coldest, row.low);
                warmest = std::max(warmest, row.high);
            }
        }

        const int span = warmest - coldest;
        for (int i = 0; i < kForecastRows; i++)
        {
            const ForecastRow& row = rows[i];
            const bool empty = row.day.empty();   // jour absent de la réponse du service
            lv_obj_set_hidden(forecastIcons_[i], empty);
            lv_obj_set_hidden(forecastTracks_[i], empty);
            lv_label_set_text(forecastDays_[i], row.day.c_str());
            lv_label_set_text(forecastLows_[i], empty ? "" : Degrees(row.low).c_str());
            lv_label_set_text(forecastHighs_[i], empty ? "" : Degrees(row.high).c_str());
            lv_label_set_text(forecastRains_[i], empty ? "" : (std::to_string(row.rainPercent) + " %").c_str());
            if (empty)
            {
                continue;
            }

            lv_image_set_src(forecastIcons_[i], &iconWeather[WeatherIconIndex(row.kind)]);

            // La partie colorée de la barre. Sans écart entre les jours, elle la remplit ;
            // sinon elle garde une longueur minimale pour rester visible.
            int x = 0;
            int width = kForecastTrackWidth;
            if (span > 0)
            {
                width = std::max(6, kForecastTrackWidth * (row.high - row.low) / span);
                x = std::min(kForecastTrackWidth * (row.low - coldest) / span, kForecastTrackWidth - width);
            }

            lv_obj_set_size(forecastRanges_[i], width, kForecastTrackHeight);
            lv_obj_set_pos(forecastRanges_[i], x, 0);
        }

        // Le baromètre. Sans pression, pas de ligne : le commentaire prend sa place.
        const bool hasBarometer = !barometer.pressure.empty();
        lv_obj_set_hidden(forecastBarometer_, !hasBarometer);
        if (hasBarometer)
        {
            // La couleur dit le sens : ambre si la pression baisse (le temps se gâte), bleu
            // si elle monte, gris si elle ne bouge pas.
            const uint32_t color = barometer.direction < 0 ? kColorSelected : barometer.direction > 0 ? kColorAccent : kColorMuted;
            lv_label_set_text(forecastPressure_, barometer.pressure.c_str());
            lv_label_set_text(forecastTrend_, barometer.trend.c_str());
            lv_obj_set_style_text_color(forecastTrend_, lv_color_hex(color), 0);
            lv_obj_align(forecastTrend_, LV_ALIGN_RIGHT_MID, -kForecastPad, 0);
            lv_obj_update_layout(forecastTrend_);   // pour connaître la largeur du mot

            // De droite à gauche : le mot, la flèche s'il y a un sens, puis la pression.
            int right = kForecastPad;
            if (!barometer.trend.empty())
            {
                right += lv_obj_get_width(forecastTrend_) + 3;
            }

            const bool arrow = !barometer.trend.empty() && barometer.direction != 0;
            lv_obj_set_hidden(forecastTrendIcon_, !arrow);
            if (arrow)
            {
                lv_image_set_src(forecastTrendIcon_, &iconArrows[barometer.direction < 0 ? 0 : 1]);
                lv_obj_set_style_image_recolor(forecastTrendIcon_, lv_color_hex(color), 0);
                lv_obj_align(forecastTrendIcon_, LV_ALIGN_RIGHT_MID, -right, 0);
                right += icons::kArrowDownSize;
            }

            if (!barometer.trend.empty())
            {
                right += 5;   // l'écart entre la pression et ce qui la suit
            }

            lv_obj_align(forecastPressure_, LV_ALIGN_RIGHT_MID, -right, 0);
        }

        // Le commentaire, centré en hauteur dans la place qui reste sous la dernière carte.
        lv_label_set_text(forecastFootnote_, footnote.c_str());
        lv_obj_update_layout(forecastFootnote_);   // sa hauteur dépend du nombre de lignes
        const int top = hasBarometer ? kForecastBarometerY + kForecastBarometerHeight + kForecastGap : kForecastBarometerY;
        const int free = kForecastBottom - top - lv_obj_get_height(forecastFootnote_);
        lv_obj_set_pos(forecastFootnote_, kMargin, top + std::max(free, 0) / 2);

        lv_obj_move_foreground(forecast_);
        lv_obj_set_hidden(forecast_, false);
        UpdateScene();   // la scène météo se met en pause ou reprend
    }

    void CompanionScreen::HideForecast()
    {
        if (!started_ || forecast_ == nullptr)
        {
            return;
        }

        DisplayLock lock;
        lv_obj_set_hidden(forecast_, true);
        UpdateScene();   // la scène météo se met en pause ou reprend
    }

    // -----------------------------------------------------------------------
    // Les réglages
    // -----------------------------------------------------------------------
    namespace {
        // Les durées proposées, en secondes (0 = jamais). Toucher un bouton de durée
        // passe à la suivante, et revient à la première après la dernière.
        constexpr int kIdleSeconds[4] = {60, 5 * 60, 15 * 60, 0};        // l'horloge de veille
        constexpr int kOffSeconds[4] = {5 * 60, 15 * 60, 60 * 60, 0};    // l'extinction de l'écran

        constexpr int kMinBrightness = 10;   // en dessous, l'écran deviendrait illisible

        // La mise en page, en points d'écran. Le panneau : un titre et la croix de fermeture,
        // qui restent en place, puis une liste qui défile sous le doigt. La liste contient
        // une carte de neuf lignes, séparées par un filet, plus haute que l'écran.
        constexpr int kSettingsHeaderY = 10;
        constexpr int kSettingsListY = 56;           // où commence la liste, sous l'en-tête
        constexpr int kSettingsCardY = 4;            // la carte, dans la liste
        // Les panneaux sans liste (page web, réveil) : leur première carte commence sous
        // l'en-tête, qui porte le titre et le bouton de fermeture.
        constexpr int kPanelCardY = 60;
        constexpr int kSettingsBottom = 20;          // marge sous le dernier élément de la liste
        constexpr int kSettingsPad = 14;             // marge intérieure de la carte, à gauche et à droite
        constexpr int kSettingsChip = 34;            // la pastille carrée qui porte l'icône
        constexpr int kSettingsTextX = kSettingsPad + kSettingsChip + 10;   // où commencent les mots
        constexpr int kSettingsSliderRow = 70;       // hauteur d'une ligne à curseur
        constexpr int kSettingsValueRow = 58;        // hauteur d'une ligne à bouton ou à interrupteur
        constexpr int kSettingsControlHeight = 36;   // hauteur d'un bouton de durée
        constexpr int kSettingsDurationWidth = 84;   // sa largeur : de quoi écrire « Jamais » et la pointe
        constexpr int kSettingsKnob = 18;            // diamètre du bouton rond d'un curseur
        constexpr int kSettingsCardHeight = 2 * kSettingsSliderRow + 9 * kSettingsValueRow + 10;   // + 10 filets
        // Le haut de la ligne « Page web », la dernière, et celui de la ligne « Batterie », juste au-dessus.
        constexpr int kSettingsWebRowY = kSettingsCardHeight - kSettingsValueRow;
        constexpr int kSettingsPowerRowY = kSettingsWebRowY - 1 - kSettingsValueRow;

        // Le panneau « Page web » : le code QR dans un carré blanc, au milieu d'une carte.
        constexpr int kWebCardHeight = 300;
        constexpr int kWebQrBox = 212;    // le carré blanc
        constexpr int kWebQrSize = 200;   // le code lui-même, marge blanche comprise
        constexpr uint32_t kColorDonePressed = 0xA9DAF7;   // un bouton bleu (« Arrêter », « Vu ») sous le doigt

        // Écrit une durée sur un libellé : « 5 min », « 1 h », ou « Jamais » pour zéro.
        void SetDurationText(lv_obj_t* label, int seconds)
        {
            if (seconds <= 0)
            {
                lv_label_set_text(label, "Jamais");
            }
            else if (seconds < 3600)
            {
                lv_label_set_text_fmt(label, "%d min", seconds / 60);
            }
            else
            {
                lv_label_set_text_fmt(label, "%d h", seconds / 3600);
            }
        }

        // La durée qui suit "current" dans la liste ; la première si "current" est la
        // dernière, ou n'y figure pas.
        int NextChoice(const int (&choices)[4], int current)
        {
            for (int i = 0; i < 4; i++)
            {
                if (choices[i] == current)
                {
                    return choices[(i + 1) % 4];
                }
            }
            return choices[0];
        }

        // Crée un curseur (≈ un TrackBar / Slider) à notre goût : une piste sombre, la
        // partie remplie en bleu, un bouton rond clair.
        lv_obj_t* CreateSlider(lv_obj_t* parent, int x, int y, int width, int minimum, int maximum)
        {
            lv_obj_t* slider = lv_slider_create(parent);
            lv_obj_remove_style_all(slider);
            lv_obj_set_size(slider, width, 6);
            lv_obj_set_pos(slider, x, y);
            lv_slider_set_range(slider, minimum, maximum);

            // LV_PART_MAIN : la piste. LV_PART_INDICATOR : sa partie remplie. LV_PART_KNOB : le bouton.
            lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_bg_color(slider, lv_color_hex(kColorTile), LV_PART_MAIN);
            lv_obj_set_style_radius(slider, LV_RADIUS_CIRCLE, LV_PART_MAIN);
            lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_INDICATOR);
            lv_obj_set_style_bg_color(slider, lv_color_hex(kColorAccent), LV_PART_INDICATOR);
            lv_obj_set_style_radius(slider, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
            lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_KNOB);
            lv_obj_set_style_bg_color(slider, lv_color_hex(kColorText), LV_PART_KNOB);
            lv_obj_set_style_radius(slider, LV_RADIUS_CIRCLE, LV_PART_KNOB);
            // Le bouton dépasse la piste (6 points de haut) de 6 points de chaque côté.
            lv_obj_set_style_pad_all(slider, (kSettingsKnob - 6) / 2, LV_PART_KNOB);

            // La zone sensible déborde : un doigt n'est pas une souris. Pas trop cependant :
            // un doigt posé sur un curseur le fait glisser, il ne fait pas défiler la liste.
            lv_obj_set_ext_click_area(slider, 16);
            return slider;
        }

        // Pose en tête de ligne la pastille et son icône. "rowY" est le haut de la ligne
        // dans la carte, "rowHeight" sa hauteur : la pastille est centrée dans la ligne.
        void CreateChip(lv_obj_t* card, int rowY, int rowHeight, const lv_image_dsc_t& icon)
        {
            lv_obj_t* chip = CreateBox(card, kColorTile, 10);
            lv_obj_set_size(chip, kSettingsChip, kSettingsChip);
            lv_obj_set_pos(chip, kSettingsPad, rowY + (rowHeight - kSettingsChip) / 2);
            lv_obj_center(CreateIcon(chip, icon, kColorAccent));
        }

        // Le filet entre deux lignes : il part des mots, pas du bord, comme dans une liste de téléphone.
        void CreateDivider(lv_obj_t* card, int y)
        {
            lv_obj_t* divider = CreateBox(card, kColorGrid, 0);
            lv_obj_set_size(divider, kContentWidth - kSettingsTextX, 1);
            lv_obj_set_pos(divider, kSettingsTextX, y);
        }

        // Le mot d'une ligne à bouton ou à interrupteur, centré dans la hauteur de la ligne.
        lv_obj_t* CreateRowLabel(lv_obj_t* card, int rowY, const char* text)
        {
            lv_obj_t* label = CreateLabel(card, fontLabel, kColorText, text);
            lv_obj_set_pos(label, kSettingsTextX, rowY + (kSettingsValueRow - 18) / 2);
            return label;
        }

        // Un interrupteur (≈ ToggleSwitch) aux couleurs de l'écran, de 48 sur 28.
        lv_obj_t* CreateSwitch(lv_obj_t* parent, int x, int y)
        {
            lv_obj_t* toggle = lv_switch_create(parent);
            lv_obj_remove_style_all(toggle);
            lv_obj_set_size(toggle, 48, 28);
            lv_obj_set_pos(toggle, x, y);
            // La piste, sombre ; elle devient bleue quand l'interrupteur est sur « oui ».
            // Un style peut ne valoir que pour une partie de l'objet ET un état : on additionne les deux.
            const lv_style_selector_t checkedTrack =
                static_cast<lv_style_selector_t>(LV_PART_INDICATOR) | static_cast<lv_style_selector_t>(LV_STATE_CHECKED);
            lv_obj_set_style_bg_opa(toggle, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_bg_color(toggle, lv_color_hex(kColorTile), LV_PART_MAIN);
            lv_obj_set_style_radius(toggle, LV_RADIUS_CIRCLE, LV_PART_MAIN);
            lv_obj_set_style_bg_opa(toggle, LV_OPA_COVER, checkedTrack);
            lv_obj_set_style_bg_color(toggle, lv_color_hex(kColorAccent), checkedTrack);
            lv_obj_set_style_radius(toggle, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
            // Le bouton rond, un peu plus petit que la piste.
            lv_obj_set_style_bg_opa(toggle, LV_OPA_COVER, LV_PART_KNOB);
            lv_obj_set_style_bg_color(toggle, lv_color_hex(kColorText), LV_PART_KNOB);
            lv_obj_set_style_radius(toggle, LV_RADIUS_CIRCLE, LV_PART_KNOB);
            lv_obj_set_style_pad_all(toggle, -3, LV_PART_KNOB);
            lv_obj_set_ext_click_area(toggle, 12);
            return toggle;
        }

        // Un bouton de durée : un rectangle arrondi, la durée à gauche, une pointe à droite.
        // Rend le libellé de la durée par "value".
        lv_obj_t* CreateDurationButton(lv_obj_t* card, int rowY, lv_obj_t*& value)
        {
            lv_obj_t* button = CreateBox(card, kColorTile, 10);
            lv_obj_set_size(button, kSettingsDurationWidth, kSettingsControlHeight);
            lv_obj_set_pos(button, kContentWidth - kSettingsPad - kSettingsDurationWidth,
                           rowY + (kSettingsValueRow - kSettingsControlHeight) / 2);
            lv_obj_set_style_bg_color(button, lv_color_hex(kColorTilePressed), LV_STATE_PRESSED);
            lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_ext_click_area(button, 8);

            value = CreateLabel(button, fontSmallBold, kColorText, "");
            lv_obj_align(value, LV_ALIGN_LEFT_MID, 10, 0);
            lv_obj_align(CreateIcon(button, iconChevron, kColorMuted), LV_ALIGN_RIGHT_MID, -7, 0);
            return button;
        }
    }

    void CompanionScreen::CreateSettings()
    {
        // Le panneau capte le doigt (pour que les tuiles, dessous, ne le reçoivent pas),
        // mais il ne se referme que par son bouton : on y fait glisser des curseurs.
        settings_ = CreateBox(lv_screen_active(), kColorBackground, 0);
        lv_obj_set_size(settings_, kScreenWidth, kScreenHeight);
        lv_obj_set_pos(settings_, 0, 0);
        lv_obj_add_flag(settings_, LV_OBJ_FLAG_CLICKABLE);

        // --- L'en-tête : le titre à gauche, la croix de fermeture à droite, comme sur les
        // autres panneaux. Refermer garde ce qui a été réglé.
        lv_obj_t* title = CreateLabel(settings_, fontTitle, kColorText, "R\xC3\xA9glages");
        lv_obj_set_pos(title, kMargin + 4, kSettingsHeaderY + 9);

        lv_obj_t* close = lv_button_create(settings_);
        lv_obj_remove_style_all(close);
        lv_obj_set_size(close, 40, 40);
        lv_obj_align(close, LV_ALIGN_TOP_RIGHT, -kMargin, kSettingsHeaderY);
        lv_obj_set_style_radius(close, 12, 0);
        lv_obj_set_style_bg_opa(close, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(close, lv_color_hex(kColorTile), 0);
        lv_obj_set_style_bg_color(close, lv_color_hex(kColorTilePressed), LV_STATE_PRESSED);
        lv_obj_set_ext_click_area(close, 8);
        lv_obj_center(CreateIcon(close, iconClose, kColorText));
        lv_obj_add_event_cb(close, OnSettingsCloseClicked, LV_EVENT_CLICKED, this);

        // --- La liste : une fenêtre sur un contenu plus haut qu'elle (≈ un ScrollViewer).
        // Le doigt la fait défiler de haut en bas, avec les deux effets d'un téléphone :
        //   - la LANCÉE : lâchée en mouvement, elle continue seule en ralentissant ;
        //   - l'ÉLASTIQUE : tirée au-delà de son bord, elle résiste puis revient en place.
        // Elle doit capter le doigt (CLICKABLE) : c'est l'objet touché qui défile, ou, s'il ne
        // défile pas lui-même (un mot, un interrupteur), son parent.
        settingsList_ = CreateBox(settings_, kColorBackground, 0);
        lv_obj_set_size(settingsList_, kScreenWidth, kScreenHeight - kSettingsListY);
        lv_obj_set_pos(settingsList_, 0, kSettingsListY);
        lv_obj_add_flag(settingsList_, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(settingsList_, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(settingsList_, LV_OBJ_FLAG_SCROLL_MOMENTUM);
        lv_obj_add_flag(settingsList_, LV_OBJ_FLAG_SCROLL_ELASTIC);
        lv_obj_set_scroll_dir(settingsList_, LV_DIR_VER);
        lv_obj_set_style_pad_bottom(settingsList_, kSettingsBottom, 0);

        // La barre de défilement : un trait fin à droite, visible seulement pendant le mouvement.
        lv_obj_set_scrollbar_mode(settingsList_, LV_SCROLLBAR_MODE_ACTIVE);
        lv_obj_set_style_bg_color(settingsList_, lv_color_hex(kColorMuted), LV_PART_SCROLLBAR);
        lv_obj_set_style_bg_opa(settingsList_, LV_OPA_50, LV_PART_SCROLLBAR);
        lv_obj_set_style_width(settingsList_, 3, LV_PART_SCROLLBAR);
        lv_obj_set_style_radius(settingsList_, LV_RADIUS_CIRCLE, LV_PART_SCROLLBAR);
        lv_obj_set_style_pad_right(settingsList_, 3, LV_PART_SCROLLBAR);

        // --- La carte : les onze lignes. Tout ce qui suit se place par rapport à elle. ---
        lv_obj_t* card = CreateBox(settingsList_, kColorCard, 16);
        lv_obj_set_size(card, kContentWidth, kSettingsCardHeight);
        lv_obj_set_pos(card, kMargin, kSettingsCardY);

        // Un curseur commence et finit un demi-bouton en retrait : à zéro, le bouton rond
        // reste ainsi aligné sur les mots au lieu de déborder à gauche.
        const int sliderX = kSettingsTextX + kSettingsKnob / 2;
        const int sliderWidth = kContentWidth - kSettingsPad - kSettingsKnob / 2 - sliderX;

        // Ligne 1 : le volume.
        int y = 0;
        CreateChip(card, y, kSettingsSliderRow, iconSettings[0]);
        lv_obj_set_pos(CreateLabel(card, fontLabel, kColorText, "Volume"), kSettingsTextX, y + 12);
        volumeValue_ = CreateLabel(card, fontSmall, kColorMuted, "");
        volumeSlider_ = CreateSlider(card, sliderX, y + 46, sliderWidth, 0, 100);
        lv_obj_add_event_cb(volumeSlider_, OnVolumeChanged, LV_EVENT_VALUE_CHANGED, this);
        lv_obj_add_event_cb(volumeSlider_, OnVolumeReleased, LV_EVENT_RELEASED, this);
        y += kSettingsSliderRow;
        CreateDivider(card, y++);

        // Ligne 2 : la luminosité.
        CreateChip(card, y, kSettingsSliderRow, iconSettings[1]);
        lv_obj_set_pos(CreateLabel(card, fontLabel, kColorText, "Luminosit\xC3\xA9"), kSettingsTextX, y + 12);
        brightnessValue_ = CreateLabel(card, fontSmall, kColorMuted, "");
        brightnessSlider_ = CreateSlider(card, sliderX, y + 46, sliderWidth, kMinBrightness, 100);
        lv_obj_add_event_cb(brightnessSlider_, OnBrightnessChanged, LV_EVENT_VALUE_CHANGED, this);
        y += kSettingsSliderRow;
        CreateDivider(card, y++);

        // Ligne 3 : le délai avant l'horloge de veille.
        CreateChip(card, y, kSettingsValueRow, iconSettings[2]);
        CreateRowLabel(card, y, "Horloge de veille");
        lv_obj_t* idleButton = CreateDurationButton(card, y, idleValue_);
        lv_obj_add_event_cb(idleButton, OnIdleChoiceClicked, LV_EVENT_CLICKED, this);
        y += kSettingsValueRow;
        CreateDivider(card, y++);

        // Ligne 4 : une citation sous l'horloge de veille.
        CreateChip(card, y, kSettingsValueRow, iconSettings[7]);
        CreateRowLabel(card, y, "Citations");
        quotesSwitch_ = CreateSwitch(card, kContentWidth - kSettingsPad - 48, y + (kSettingsValueRow - 28) / 2);
        lv_obj_add_event_cb(quotesSwitch_, OnQuotesSwitchChanged, LV_EVENT_VALUE_CHANGED, this);
        y += kSettingsValueRow;
        CreateDivider(card, y++);

        // Ligne 5 : la veille automatique de l'écran, un interrupteur (≈ ToggleSwitch).
        CreateChip(card, y, kSettingsValueRow, iconSettings[3]);
        CreateRowLabel(card, y, "Veille automatique");
        standbySwitch_ = CreateSwitch(card, kContentWidth - kSettingsPad - 48, y + (kSettingsValueRow - 28) / 2);
        lv_obj_add_event_cb(standbySwitch_, OnStandbySwitchChanged, LV_EVENT_VALUE_CHANGED, this);
        y += kSettingsValueRow;
        CreateDivider(card, y++);

        // Ligne 6 : le délai avant l'extinction de l'écran.
        CreateChip(card, y, kSettingsValueRow, iconSettings[4]);
        offText_ = CreateRowLabel(card, y, "\xC3\x89" "cran \xC3\xA9teint apr\xC3\xA8s");
        offButton_ = CreateDurationButton(card, y, offValue_);
        lv_obj_add_event_cb(offButton_, OnOffChoiceClicked, LV_EVENT_CLICKED, this);
        y += kSettingsValueRow;
        CreateDivider(card, y++);

        // Ligne 7 : le détecteur de mouvement rallume l'écran et le garde allumé tant que
        // quelqu'un bouge devant lui. Sans détecteur branché, l'interrupteur est sans effet.
        CreateChip(card, y, kSettingsValueRow, iconSettings[6]);
        motionText_ = CreateRowLabel(card, y, "R\xC3\xA9veil au mouvement");
        motionSwitch_ = CreateSwitch(card, kContentWidth - kSettingsPad - 48, y + (kSettingsValueRow - 28) / 2);
        lv_obj_add_event_cb(motionSwitch_, OnMotionSwitchChanged, LV_EVENT_VALUE_CHANGED, this);
        y += kSettingsValueRow;
        CreateDivider(card, y++);

        // Ligne 8 : le bonjour du matin et le bonsoir, dits à la première arrivée vue par le
        // détecteur de mouvement.
        CreateChip(card, y, kSettingsValueRow, iconSettings[8]);
        CreateRowLabel(card, y, "Bonjour et bonsoir");
        greetingsSwitch_ = CreateSwitch(card, kContentWidth - kSettingsPad - 48, y + (kSettingsValueRow - 28) / 2);
        lv_obj_add_event_cb(greetingsSwitch_, OnGreetingsSwitchChanged, LV_EVENT_VALUE_CHANGED, this);
        y += kSettingsValueRow;
        CreateDivider(card, y++);

        // Ligne 9 : l'écran retourné, pour une carte posée tête en bas (prises vers le haut,
        // par exemple). Le changement se fait à la fermeture du panneau, pas sous le doigt.
        CreateChip(card, y, kSettingsValueRow, iconSettings[9]);
        CreateRowLabel(card, y, "\xC3\x89" "cran retourn\xC3\xA9");
        flipSwitch_ = CreateSwitch(card, kContentWidth - kSettingsPad - 48, y + (kSettingsValueRow - 28) / 2);
        lv_obj_add_event_cb(flipSwitch_, OnFlipSwitchChanged, LV_EVENT_VALUE_CHANGED, this);
        y += kSettingsValueRow;
        CreateDivider(card, y++);

        // Ligne 10 : la batterie, à lire seulement (rien à toucher).
        CreateChip(card, y, kSettingsValueRow, iconSettings[10]);
        CreateRowLabel(card, y, "Batterie");
        powerValue_ = CreateLabel(card, fontSmall, kColorMuted, "");
        y += kSettingsValueRow;
        CreateDivider(card, y++);

        // Ligne 11 : la page web de la carte. L'adresse à droite, puis une pointe ; toute la
        // ligne répond au doigt et ouvre le panneau du code QR.
        CreateChip(card, y, kSettingsValueRow, iconSettings[5]);
        CreateRowLabel(card, y, "Page web");
        lv_obj_t* arrow = CreateIcon(card, iconChevron, kColorMuted);
        lv_obj_set_pos(arrow, kContentWidth - kSettingsPad - 12, y + (kSettingsValueRow - 12) / 2);
        webValue_ = CreateLabel(card, fontSmall, kColorMuted, "");
        // Une boîte invisible posée sur la ligne (créée en dernier, donc au-dessus) : c'est
        // elle qui reçoit le toucher, où qu'il tombe dans la ligne.
        webRow_ = CreateBox(card, kColorCard, 0);
        lv_obj_set_style_bg_opa(webRow_, LV_OPA_TRANSP, 0);
        lv_obj_set_size(webRow_, kContentWidth, kSettingsValueRow);
        lv_obj_set_pos(webRow_, 0, y);
        lv_obj_add_event_cb(webRow_, OnWebRowClicked, LV_EVENT_CLICKED, this);

        // --- Sous la carte : le mode d'emploi des boutons de durée ---
        lv_obj_t* hint = CreateLabel(settingsList_, fontSmall, kColorMuted, "Touchez une dur\xC3\xA9" "e pour la changer.");
        lv_obj_set_pos(hint, kMargin + 4, kSettingsCardY + kSettingsCardHeight + 12);
    }

    void CompanionScreen::RefreshSettings()
    {
        // Les valeurs écrites à droite de chaque mot : « 60 % », ou « Muet » pour un volume nul.
        const int volume = settingVolume_;
        if (volume == 0)
        {
            lv_label_set_text(volumeValue_, "Muet");
        }
        else
        {
            lv_label_set_text_fmt(volumeValue_, "%d %%", volume);
        }

        lv_label_set_text_fmt(brightnessValue_, "%d %%", settingBrightness_.load());

        // Alignées à droite dans la carte ; à refaire à chaque fois, la largeur du texte change.
        lv_obj_align(volumeValue_, LV_ALIGN_TOP_RIGHT, -kSettingsPad, 14);
        lv_obj_align(brightnessValue_, LV_ALIGN_TOP_RIGHT, -kSettingsPad, kSettingsSliderRow + 1 + 14);

        // Les deux durées, écrites sur leur bouton.
        SetDurationText(idleValue_, settingIdleSeconds_);
        SetDurationText(offValue_, settingOffSeconds_);

        // L'interrupteur. Veille automatique coupée : les lignes du délai d'extinction et du
        // réveil au mouvement pâlissent et ne répondent plus au doigt, pour montrer qu'elles
        // ne servent à rien (un écran qui ne s'endort pas n'a pas à être réveillé).
        const bool automatic = settingAutoStandby_;
        if (automatic)
        {
            lv_obj_add_state(standbySwitch_, LV_STATE_CHECKED);
            lv_obj_add_flag(offButton_, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_flag(motionSwitch_, LV_OBJ_FLAG_CLICKABLE);
        }
        else
        {
            lv_obj_remove_state(standbySwitch_, LV_STATE_CHECKED);
            lv_obj_remove_flag(offButton_, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_remove_flag(motionSwitch_, LV_OBJ_FLAG_CLICKABLE);
        }

        const lv_opa_t opacity = automatic ? LV_OPA_COVER : LV_OPA_40;
        lv_obj_set_style_opa(offText_, opacity, 0);
        lv_obj_set_style_opa(offButton_, opacity, 0);
        lv_obj_set_style_opa(motionText_, opacity, 0);
        lv_obj_set_style_opa(motionSwitch_, opacity, 0);
        if (settingWakeOnMotion_)
        {
            lv_obj_add_state(motionSwitch_, LV_STATE_CHECKED);
        }
        else
        {
            lv_obj_remove_state(motionSwitch_, LV_STATE_CHECKED);
        }

        // Les deux interrupteurs indépendants : les citations, le bonjour et le bonsoir.
        lv_obj_set_state(quotesSwitch_, LV_STATE_CHECKED, settingQuotes_);
        lv_obj_set_state(greetingsSwitch_, LV_STATE_CHECKED, settingGreetings_);
        lv_obj_set_state(flipSwitch_, LV_STATE_CHECKED, settingFlipped_);

        // La batterie, alignée à droite comme les autres valeurs.
        lv_label_set_text(powerValue_, powerText_.empty() ? "Inconnue" : powerText_.c_str());
        lv_obj_align(powerValue_, LV_ALIGN_TOP_RIGHT, -kSettingsPad, kSettingsPowerRowY + (kSettingsValueRow - 16) / 2);

        // La page web : son adresse, ou « Sans Wi-Fi » (la ligne ne répond alors plus au doigt).
        const bool online = !web_.address.empty();
        lv_label_set_text(webValue_, online ? web_.address.c_str() : "Sans Wi-Fi");
        lv_obj_align(webValue_, LV_ALIGN_TOP_RIGHT, -(kSettingsPad + 12 + 6),
                     kSettingsWebRowY + (kSettingsValueRow - 16) / 2);
        if (online)
        {
            lv_obj_add_flag(webRow_, LV_OBJ_FLAG_CLICKABLE);
        }
        else
        {
            lv_obj_remove_flag(webRow_, LV_OBJ_FLAG_CLICKABLE);
        }
    }

    // -----------------------------------------------------------------------
    // Le panneau « Page web » : l'adresse de la page en code QR
    // -----------------------------------------------------------------------
    void CompanionScreen::CreateWebPanel()
    {
        // Un panneau plein écran, par-dessus les réglages.
        webPanel_ = CreateBox(lv_screen_active(), kColorBackground, 0);
        lv_obj_set_size(webPanel_, kScreenWidth, kScreenHeight);
        lv_obj_set_pos(webPanel_, 0, 0);
        lv_obj_add_flag(webPanel_, LV_OBJ_FLAG_CLICKABLE);   // les réglages, dessous, ne reçoivent rien

        // --- L'en-tête : le titre à gauche, le bouton de fermeture à droite ---
        lv_obj_t* title = CreateLabel(webPanel_, fontTitle, kColorText, "Page web");
        lv_obj_set_pos(title, kMargin + 4, kSettingsHeaderY + 9);

        lv_obj_t* close = lv_button_create(webPanel_);
        lv_obj_remove_style_all(close);
        lv_obj_set_size(close, 40, 40);
        lv_obj_align(close, LV_ALIGN_TOP_RIGHT, -kMargin, kSettingsHeaderY);
        lv_obj_set_style_radius(close, 12, 0);
        lv_obj_set_style_bg_opa(close, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(close, lv_color_hex(kColorTile), 0);
        lv_obj_set_style_bg_color(close, lv_color_hex(kColorTilePressed), LV_STATE_PRESSED);
        lv_obj_center(CreateIcon(close, iconClose, kColorText));
        lv_obj_add_event_cb(close, OnWebCloseClicked, LV_EVENT_CLICKED, this);

        // --- La carte : le code dans son carré blanc, puis l'adresse en clair ---
        lv_obj_t* card = CreateBox(webPanel_, kColorCard, 16);
        lv_obj_set_size(card, kContentWidth, kWebCardHeight);
        lv_obj_set_pos(card, kMargin, kPanelCardY);

        // Un lecteur de code QR veut du sombre sur du clair, avec une marge claire autour.
        lv_obj_t* white = CreateBox(card, 0xFFFFFF, 12);
        lv_obj_set_size(white, kWebQrBox, kWebQrBox);
        lv_obj_align(white, LV_ALIGN_TOP_MID, 0, 16);

        webQr_ = lv_qrcode_create(white);
        lv_qrcode_set_size(webQr_, kWebQrSize);
        lv_qrcode_set_dark_color(webQr_, lv_color_hex(kColorBackground));
        lv_qrcode_set_light_color(webQr_, lv_color_hex(0xFFFFFF));
        lv_obj_center(webQr_);

        webAddressLabel_ = CreateLabel(card, fontComment, kColorText, "");
        webNameLabel_ = CreateLabel(card, fontSmall, kColorMuted, "");

        // --- Sous la carte : le mode d'emploi, sur quelques lignes centrées. Son texte
        //     est posé à chaque ouverture : il dépend du réseau où se trouve la carte. ---
        webHint_ = CreateLabel(webPanel_, fontSmall, kColorMuted, "");
        lv_obj_set_width(webHint_, kContentWidth - 48);
        lv_obj_set_style_text_align(webHint_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(webHint_, LV_ALIGN_TOP_MID, 0, kPanelCardY + kWebCardHeight + 18);
    }

    void CompanionScreen::OnWebRowClicked(lv_event_t* event)
    {
        // Tâche LVGL, verrou déjà pris. Tout se passe dans l'écran : pas de demande à déposer.
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        const WebAccess& web = screen->web_;
        if (web.address.empty())
        {
            return;
        }

        if (screen->webPanel_ == nullptr)
        {
            screen->CreateWebPanel();
        }

        // Le code est redessiné à chaque ouverture : l'adresse a pu changer entre-temps.
        // Par défaut il contient l'adresse de la page ; sinon ce qu'on nous a donné (le
        // code d'un réseau Wi-Fi, que le téléphone rejoint en le scannant).
        const std::string code = web.qrText.empty() ? "http://" + web.address + "/" : web.qrText;
        lv_qrcode_update(screen->webQr_, code.c_str(), static_cast<uint32_t>(code.size()));

        // L'adresse, puis le second nom s'il y en a un (sinon l'adresse descend un peu,
        // pour rester au milieu de la place libre).
        const bool named = !web.detail.empty();
        lv_label_set_text(screen->webAddressLabel_, web.title.empty() ? web.address.c_str() : web.title.c_str());
        lv_label_set_text(screen->webNameLabel_, web.detail.c_str());
        lv_label_set_text(screen->webHint_, web.hint.empty()
                                                ? "Scanne ce code avec ton t\xC3\xA9l\xC3\xA9phone, connect\xC3\xA9 au m\xC3\xAAme Wi-Fi."
                                                : web.hint.c_str());
        lv_obj_align(screen->webAddressLabel_, LV_ALIGN_TOP_MID, 0, 16 + kWebQrBox + (named ? 12 : 24));
        lv_obj_align(screen->webNameLabel_, LV_ALIGN_TOP_MID, 0, 16 + kWebQrBox + 38);

        lv_obj_move_foreground(screen->webPanel_);
        lv_obj_set_hidden(screen->webPanel_, false);
    }

    void CompanionScreen::OnWebCloseClicked(lv_event_t* event)
    {
        // On revient aux réglages, restés dessous.
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        lv_obj_set_hidden(screen->webPanel_, true);
    }

    void CompanionScreen::OnVolumeChanged(lv_event_t* event)
    {
        // Tâche LVGL, verrou déjà pris. Le doigt glisse : on retient la valeur et on l'écrit.
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        screen->settingVolume_ = lv_slider_get_value(screen->volumeSlider_);
        screen->RefreshSettings();
    }

    void CompanionScreen::OnVolumeReleased(lv_event_t* event)
    {
        // Le doigt lâche le curseur : c'est le moment de faire entendre le nouveau volume.
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        if (screen->volumeHandler_ != nullptr)
        {
            screen->volumeHandler_(screen->settingVolume_);
        }
    }

    void CompanionScreen::OnBrightnessChanged(lv_event_t* event)
    {
        // La luminosité s'applique tout de suite : on règle à l'œil, en regardant l'écran.
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        screen->settingBrightness_ = lv_slider_get_value(screen->brightnessSlider_);
        bsp_display_brightness_set(screen->settingBrightness_);
        screen->RefreshSettings();
    }

    void CompanionScreen::OnIdleChoiceClicked(lv_event_t* event)
    {
        // Un toucher sur le bouton de durée : on passe à la durée suivante.
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        screen->settingIdleSeconds_ = NextChoice(kIdleSeconds, screen->settingIdleSeconds_);
        screen->RefreshSettings();
    }

    void CompanionScreen::OnStandbySwitchChanged(lv_event_t* event)
    {
        // L'interrupteur a déjà changé d'état tout seul : on lit où il en est.
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        screen->settingAutoStandby_ = lv_obj_has_state(screen->standbySwitch_, LV_STATE_CHECKED);
        screen->RefreshSettings();
    }

    void CompanionScreen::OnOffChoiceClicked(lv_event_t* event)
    {
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        screen->settingOffSeconds_ = NextChoice(kOffSeconds, screen->settingOffSeconds_);
        screen->RefreshSettings();
    }

    void CompanionScreen::OnMotionSwitchChanged(lv_event_t* event)
    {
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        screen->settingWakeOnMotion_ = lv_obj_has_state(screen->motionSwitch_, LV_STATE_CHECKED);
    }

    void CompanionScreen::OnQuotesSwitchChanged(lv_event_t* event)
    {
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        screen->settingQuotes_ = lv_obj_has_state(screen->quotesSwitch_, LV_STATE_CHECKED);
    }

    void CompanionScreen::OnGreetingsSwitchChanged(lv_event_t* event)
    {
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        screen->settingGreetings_ = lv_obj_has_state(screen->greetingsSwitch_, LV_STATE_CHECKED);
    }

    void CompanionScreen::OnFlipSwitchChanged(lv_event_t* event)
    {
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        screen->settingFlipped_ = lv_obj_has_state(screen->flipSwitch_, LV_STATE_CHECKED);
    }

    void CompanionScreen::OnSettingsCloseClicked(lv_event_t* event)
    {
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        lv_obj_set_hidden(screen->settings_, true);
        if (screen->webPanel_ != nullptr)
        {
            lv_obj_set_hidden(screen->webPanel_, true);
        }
        if (screen->settingsHandler_ != nullptr)
        {
            screen->settingsHandler_(screen->settingsIndex_);
        }
    }

    void CompanionScreen::ShowSettings(const Settings& settings, ValueHandler onVolume, TileHandler onClose, int index,
                                       const WebAccess& web)
    {
        if (!started_)
        {
            return;
        }

        DisplayLock lock;
        volumeHandler_ = onVolume;
        settingsHandler_ = onClose;
        settingsIndex_ = index;
        web_ = web;
        if (settings_ == nullptr)
        {
            CreateSettings();
        }

        // On part des valeurs données : les curseurs se placent, les libellés suivent.
        settingVolume_ = std::clamp(settings.volume, 0, 100);
        settingBrightness_ = std::clamp(settings.brightness, kMinBrightness, 100);
        settingIdleSeconds_ = settings.idleSeconds;
        settingAutoStandby_ = settings.autoStandby;
        settingOffSeconds_ = settings.offSeconds;
        settingWakeOnMotion_ = settings.wakeOnMotion;
        settingQuotes_ = settings.quotes;
        settingGreetings_ = settings.greetings;
        settingFlipped_ = settings.flipped;
        lv_slider_set_value(volumeSlider_, settingVolume_, LV_ANIM_OFF);
        lv_slider_set_value(brightnessSlider_, settingBrightness_, LV_ANIM_OFF);
        RefreshSettings();

        // Déjà à l'écran (les valeurs viennent de changer par la page web) : une simple
        // mise à jour, sans le repasser devant le panneau du code QR.
        if (lv_obj_has_flag(settings_, LV_OBJ_FLAG_HIDDEN))
        {
            lv_obj_scroll_to_y(settingsList_, 0, LV_ANIM_OFF);   // la liste repart du haut
            lv_obj_move_foreground(settings_);
            lv_obj_set_hidden(settings_, false);
        }
        UpdateScene();   // la scène météo se met en pause ou reprend
    }

    CompanionScreen::Settings CompanionScreen::CurrentSettings() const
    {
        Settings settings;
        settings.volume = settingVolume_;
        settings.brightness = settingBrightness_;
        settings.idleSeconds = settingIdleSeconds_;
        settings.autoStandby = settingAutoStandby_;
        settings.offSeconds = settingOffSeconds_;
        settings.wakeOnMotion = settingWakeOnMotion_;
        settings.quotes = settingQuotes_;
        settings.greetings = settingGreetings_;
        settings.flipped = settingFlipped_;
        return settings;
    }

    void CompanionScreen::SetPowerText(const std::string& text)
    {
        if (!started_)
        {
            return;
        }

        DisplayLock lock;
        if (text == powerText_)
        {
            return;
        }

        powerText_ = text;
        if (settings_ != nullptr)
        {
            RefreshSettings();
        }
    }

    void CompanionScreen::HideSettings()
    {
        if (!started_ || settings_ == nullptr)
        {
            return;
        }

        DisplayLock lock;
        lv_obj_set_hidden(settings_, true);
        if (webPanel_ != nullptr)
        {
            lv_obj_set_hidden(webPanel_, true);   // le panneau du code QR se referme avec les réglages
        }
        UpdateScene();   // la scène météo se met en pause ou reprend
    }

    // -----------------------------------------------------------------------
    // Le réveil : l'heure cliquable de la barre d'état, le panneau, la sonnerie
    // -----------------------------------------------------------------------
    namespace {
        // Le panneau : deux cartes sous l'en-tête. Dans la première, les heures et les
        // minutes, chacune dans une colonne (bouton +, deux chiffres, bouton -).
        constexpr int kAlarmTimeCardHeight = 180;
        constexpr int kAlarmColumnWidth = 72;
        constexpr int kAlarmStepHeight = 40;      // hauteur d'un bouton + ou -
        constexpr int kAlarmDigitsY = 16 + kAlarmStepHeight + 6;
        constexpr int kAlarmDigitsHeight = 56;
        constexpr int kAlarmColumnGap = 24;       // l'écart entre les deux colonnes, où se loge le « : »
        constexpr int kAlarmMinuteStep = 5;       // les minutes avancent de cinq en cinq
        constexpr int kAlarmOptionsY = kPanelCardY + kAlarmTimeCardHeight + 10;
        constexpr int kAlarmSwitchRow = 58;
        constexpr int kAlarmDay = 32;             // diamètre d'une pastille de jour
        constexpr int kAlarmDayPitch = 39;        // d'une pastille à la suivante
        constexpr int kAlarmOptionsHeight = kAlarmSwitchRow + 1 + 36 + kAlarmDay + 14;

        // Ce que fait un bouton + ou - : la colonne (heures ou minutes) et le sens. La valeur
        // est rangée dans le « user data » du bouton, où le gestionnaire la retrouve.
        enum AlarmStep : intptr_t { HourUp = 0, HourDown = 1, MinuteUp = 2, MinuteDown = 3 };

        // Les lettres des jours, lundi en premier.
        const char* const kDayLetters[7] = {"L", "M", "M", "J", "V", "S", "D"};
    }

    void CompanionScreen::ShowClockButton(TileHandler handler, int index)
    {
        if (!started_ || clockHandler_ != nullptr)
        {
            return;
        }

        DisplayLock lock;
        clockHandler_ = handler;
        clockIndex_ = index;

        // Une boîte invisible sur la moitié gauche de la barre : plus facile à toucher que
        // les lettres de l'heure.
        lv_obj_t* zone = CreateBox(lv_screen_active(), kColorBackground, 0);
        lv_obj_set_style_bg_opa(zone, LV_OPA_TRANSP, 0);
        lv_obj_set_size(zone, 190, kBarHeight);
        lv_obj_set_pos(zone, 0, 0);
        lv_obj_add_flag(zone, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(zone, OnClockClicked, LV_EVENT_CLICKED, this);

        // La cloche, cachée tant que le réveil n'est pas activé.
        alarmBell_ = CreateIcon(lv_screen_active(), iconBell, kColorSelected);
        lv_obj_set_hidden(alarmBell_, true);
        lv_obj_align_to(alarmBell_, clockLabel_, LV_ALIGN_OUT_RIGHT_MID, 8, 0);
    }

    void CompanionScreen::OnClockClicked(lv_event_t* event)
    {
        // Tâche LVGL, verrou déjà pris : seulement prévenir.
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        if (screen->clockHandler_ != nullptr)
        {
            screen->clockHandler_(screen->clockIndex_);
        }
    }

    void CompanionScreen::SetAlarmArmed(bool armed)
    {
        if (!started_ || alarmBell_ == nullptr)
        {
            return;
        }

        DisplayLock lock;
        lv_obj_set_hidden(alarmBell_, !armed);
        // L'heure a pu changer de largeur depuis la dernière fois : la cloche la suit.
        lv_obj_update_layout(clockLabel_);
        lv_obj_align_to(alarmBell_, clockLabel_, LV_ALIGN_OUT_RIGHT_MID, 8, 0);
    }

    void CompanionScreen::CreateAlarm()
    {
        // Un panneau plein écran, qui ne se referme que par son bouton.
        alarm_ = CreateBox(lv_screen_active(), kColorBackground, 0);
        lv_obj_set_size(alarm_, kScreenWidth, kScreenHeight);
        lv_obj_set_pos(alarm_, 0, 0);
        lv_obj_add_flag(alarm_, LV_OBJ_FLAG_CLICKABLE);

        // --- L'en-tête ---
        lv_obj_t* title = CreateLabel(alarm_, fontTitle, kColorText, "R\xC3\xA9veil");
        lv_obj_set_pos(title, kMargin + 4, kSettingsHeaderY + 9);

        lv_obj_t* close = lv_button_create(alarm_);
        lv_obj_remove_style_all(close);
        lv_obj_set_size(close, 40, 40);
        lv_obj_align(close, LV_ALIGN_TOP_RIGHT, -kMargin, kSettingsHeaderY);
        lv_obj_set_style_radius(close, 12, 0);
        lv_obj_set_style_bg_opa(close, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(close, lv_color_hex(kColorTile), 0);
        lv_obj_set_style_bg_color(close, lv_color_hex(kColorTilePressed), LV_STATE_PRESSED);
        lv_obj_center(CreateIcon(close, iconClose, kColorText));
        lv_obj_add_event_cb(close, OnAlarmCloseClicked, LV_EVENT_CLICKED, this);

        // --- La carte de l'heure : deux colonnes de part et d'autre du « : » ---
        lv_obj_t* timeCard = CreateBox(alarm_, kColorCard, 16);
        lv_obj_set_size(timeCard, kContentWidth, kAlarmTimeCardHeight);
        lv_obj_set_pos(timeCard, kMargin, kPanelCardY);

        const int hourX = kContentWidth / 2 - kAlarmColumnGap / 2 - kAlarmColumnWidth;
        const int minuteX = kContentWidth / 2 + kAlarmColumnGap / 2;
        const int downY = kAlarmDigitsY + kAlarmDigitsHeight + 6;

        // Un bouton + ou - : "step" dit ce qu'il fait. Maintenu, il se répète.
        auto createStep = [this, timeCard](int x, int y, const char* sign, AlarmStep step) {
            lv_obj_t* button = CreateBox(timeCard, kColorTile, 12);
            lv_obj_set_size(button, kAlarmColumnWidth, kAlarmStepHeight);
            lv_obj_set_pos(button, x, y);
            lv_obj_set_style_bg_color(button, lv_color_hex(kColorTilePressed), LV_STATE_PRESSED);
            lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_ext_click_area(button, 6);
            lv_obj_center(CreateLabel(button, fontTitle, kColorText, sign));
            // Chaque objet LVGL peut porter une valeur libre (≈ la propriété Tag d'un contrôle).
            lv_obj_set_user_data(button, reinterpret_cast<void*>(static_cast<intptr_t>(step)));
            lv_obj_add_event_cb(button, OnAlarmStepClicked, LV_EVENT_SHORT_CLICKED, this);
            lv_obj_add_event_cb(button, OnAlarmStepClicked, LV_EVENT_LONG_PRESSED_REPEAT, this);
        };
        createStep(hourX, 16, "+", HourUp);
        createStep(hourX, downY, "-", HourDown);
        createStep(minuteX, 16, "+", MinuteUp);
        createStep(minuteX, downY, "-", MinuteDown);

        // Les chiffres : chacun dans une boîte de la largeur de sa colonne, pour rester
        // centré quel que soit le nombre affiché.
        auto createDigits = [timeCard](int x) {
            lv_obj_t* digits = CreateLabel(timeCard, fontDigits, kColorText, "00");
            lv_obj_set_width(digits, kAlarmColumnWidth);
            lv_obj_set_style_text_align(digits, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_pos(digits, x, kAlarmDigitsY);
            return digits;
        };
        alarmHour_ = createDigits(hourX);
        alarmMinute_ = createDigits(minuteX);
        lv_obj_t* colon = CreateLabel(timeCard, fontDigits, kColorMuted, ":");
        lv_obj_set_width(colon, kAlarmColumnGap);
        lv_obj_set_style_text_align(colon, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(colon, hourX + kAlarmColumnWidth, kAlarmDigitsY - 3);

        // --- La carte des options : l'interrupteur, puis les jours ---
        lv_obj_t* options = CreateBox(alarm_, kColorCard, 16);
        lv_obj_set_size(options, kContentWidth, kAlarmOptionsHeight);
        lv_obj_set_pos(options, kMargin, kAlarmOptionsY);

        lv_obj_set_pos(CreateLabel(options, fontLabel, kColorText, "R\xC3\xA9veil activ\xC3\xA9"), kSettingsPad,
                       (kAlarmSwitchRow - 18) / 2);
        alarmSwitch_ = CreateSwitch(options, kContentWidth - kSettingsPad - 48, (kAlarmSwitchRow - 28) / 2);
        lv_obj_add_event_cb(alarmSwitch_, OnAlarmSwitchChanged, LV_EVENT_VALUE_CHANGED, this);

        lv_obj_t* divider = CreateBox(options, kColorGrid, 0);
        lv_obj_set_size(divider, kContentWidth - 2 * kSettingsPad, 1);
        lv_obj_set_pos(divider, kSettingsPad, kAlarmSwitchRow);

        lv_obj_set_pos(CreateLabel(options, fontSmall, kColorMuted, "Jours"), kSettingsPad, kAlarmSwitchRow + 12);
        for (int day = 0; day < 7; day++)
        {
            lv_obj_t* chip = CreateBox(options, kColorTile, LV_RADIUS_CIRCLE);
            lv_obj_set_size(chip, kAlarmDay, kAlarmDay);
            lv_obj_set_pos(chip, kSettingsPad + day * kAlarmDayPitch, kAlarmSwitchRow + 1 + 36);
            lv_obj_add_flag(chip, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_set_ext_click_area(chip, 3);
            lv_obj_set_user_data(chip, reinterpret_cast<void*>(static_cast<intptr_t>(day)));
            lv_obj_add_event_cb(chip, OnAlarmDayClicked, LV_EVENT_CLICKED, this);
            alarmDays_[day] = chip;
            alarmDayLetters_[day] = CreateLabel(chip, fontSmallBold, kColorMuted, kDayLetters[day]);
            lv_obj_center(alarmDayLetters_[day]);
        }

        // --- Sous les cartes : la prochaine sonnerie ---
        alarmHint_ = CreateLabel(alarm_, fontSmall, kColorMuted, "");
        lv_obj_set_width(alarmHint_, kContentWidth);
        lv_obj_set_style_text_align(alarmHint_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(alarmHint_, kMargin, kAlarmOptionsY + kAlarmOptionsHeight + 16);
    }

    void CompanionScreen::RefreshAlarm()
    {
        lv_label_set_text_fmt(alarmHour_, "%02d", alarmHourValue_.load());
        lv_label_set_text_fmt(alarmMinute_, "%02d", alarmMinuteValue_.load());

        if (alarmEnabled_)
        {
            lv_obj_add_state(alarmSwitch_, LV_STATE_CHECKED);
        }
        else
        {
            lv_obj_remove_state(alarmSwitch_, LV_STATE_CHECKED);
        }

        // Un jour coché : pastille bleue, lettre sombre. Un jour libre : l'inverse.
        const int days = alarmDaysValue_;
        for (int day = 0; day < 7; day++)
        {
            const bool chosen = (days & (1 << day)) != 0;
            lv_obj_set_style_bg_color(alarmDays_[day], lv_color_hex(chosen ? kColorAccent : kColorTile), 0);
            lv_obj_set_style_text_color(alarmDayLetters_[day], lv_color_hex(chosen ? kColorBackground : kColorMuted), 0);
        }
    }

    void CompanionScreen::OnAlarmStepClicked(lv_event_t* event)
    {
        // Tâche LVGL, verrou déjà pris. Les heures tournent de 23 à 0, les minutes de 55 à 0.
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        auto* button = static_cast<lv_obj_t*>(lv_event_get_target(event));
        switch (static_cast<AlarmStep>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(button))))
        {
            case HourUp:   screen->alarmHourValue_ = (screen->alarmHourValue_ + 1) % 24; break;
            case HourDown: screen->alarmHourValue_ = (screen->alarmHourValue_ + 23) % 24; break;
            case MinuteUp:
                // Une minute réglée ailleurs à la minute près (07:03) rejoint d'abord le multiple de cinq.
                screen->alarmMinuteValue_ = (screen->alarmMinuteValue_ / kAlarmMinuteStep * kAlarmMinuteStep + kAlarmMinuteStep) % 60;
                break;
            default:
            {
                const int minute = screen->alarmMinuteValue_;
                const int rounded = minute % kAlarmMinuteStep == 0 ? minute - kAlarmMinuteStep : minute / kAlarmMinuteStep * kAlarmMinuteStep;
                screen->alarmMinuteValue_ = (rounded + 60) % 60;
                break;
            }
        }

        screen->RefreshAlarm();
        if (screen->alarmHandler_ != nullptr)
        {
            screen->alarmHandler_(screen->alarmChangeIndex_);
        }
    }

    void CompanionScreen::OnAlarmSwitchChanged(lv_event_t* event)
    {
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        screen->alarmEnabled_ = lv_obj_has_state(screen->alarmSwitch_, LV_STATE_CHECKED);
        if (screen->alarmHandler_ != nullptr)
        {
            screen->alarmHandler_(screen->alarmChangeIndex_);
        }
    }

    void CompanionScreen::OnAlarmDayClicked(lv_event_t* event)
    {
        // Un toucher sur une pastille coche ou décoche ce jour (« ^ » inverse un bit).
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        auto* chip = static_cast<lv_obj_t*>(lv_event_get_target(event));
        const int day = static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(chip)));
        screen->alarmDaysValue_ = screen->alarmDaysValue_ ^ (1 << day);
        screen->RefreshAlarm();
        if (screen->alarmHandler_ != nullptr)
        {
            screen->alarmHandler_(screen->alarmChangeIndex_);
        }
    }

    void CompanionScreen::OnAlarmCloseClicked(lv_event_t* event)
    {
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        lv_obj_set_hidden(screen->alarm_, true);
        if (screen->alarmHandler_ != nullptr)
        {
            screen->alarmHandler_(screen->alarmCloseIndex_);
        }
    }

    void CompanionScreen::ShowAlarm(const Alarm& alarm, TileHandler handler, int changeIndex, int closeIndex)
    {
        if (!started_)
        {
            return;
        }

        DisplayLock lock;
        alarmHandler_ = handler;
        alarmChangeIndex_ = changeIndex;
        alarmCloseIndex_ = closeIndex;
        if (alarm_ == nullptr)
        {
            CreateAlarm();
        }

        alarmEnabled_ = alarm.enabled;
        alarmHourValue_ = std::clamp(alarm.hour, 0, 23);
        alarmMinuteValue_ = std::clamp(alarm.minute, 0, 59);
        alarmDaysValue_ = alarm.days & 0x7F;
        RefreshAlarm();

        // Déjà à l'écran : une simple mise à jour, sans le repasser devant le reste.
        if (lv_obj_has_flag(alarm_, LV_OBJ_FLAG_HIDDEN))
        {
            lv_obj_move_foreground(alarm_);
            lv_obj_set_hidden(alarm_, false);
            UpdateScene();   // la scène météo se met en pause
        }
    }

    CompanionScreen::Alarm CompanionScreen::CurrentAlarm() const
    {
        Alarm alarm;
        alarm.enabled = alarmEnabled_;
        alarm.hour = alarmHourValue_;
        alarm.minute = alarmMinuteValue_;
        alarm.days = static_cast<uint8_t>(alarmDaysValue_.load());
        return alarm;
    }

    void CompanionScreen::SetAlarmHint(const std::string& text)
    {
        if (!started_ || alarm_ == nullptr)
        {
            return;
        }

        DisplayLock lock;
        lv_label_set_text(alarmHint_, text.c_str());
    }

    void CompanionScreen::HideAlarm()
    {
        if (!started_ || alarm_ == nullptr)
        {
            return;
        }

        DisplayLock lock;
        lv_obj_set_hidden(alarm_, true);
        UpdateScene();   // la scène météo reprend
    }

    bool CompanionScreen::AlarmShown() const
    {
        if (!started_ || alarm_ == nullptr)
        {
            return false;
        }

        DisplayLock lock;
        return !lv_obj_has_flag(alarm_, LV_OBJ_FLAG_HIDDEN);
    }

    void CompanionScreen::CreateRinging()
    {
        // L'écran de sonnerie : rien d'autre que l'heure et deux grands boutons, faciles à
        // viser les yeux à moitié ouverts.
        ringing_ = CreateBox(lv_screen_active(), kColorBackground, 0);
        lv_obj_set_size(ringing_, kScreenWidth, kScreenHeight);
        lv_obj_set_pos(ringing_, 0, 0);
        lv_obj_add_flag(ringing_, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_align(CreateLabel(ringing_, fontLabel, kColorSelected, "R\xC3\x89VEIL"), LV_ALIGN_TOP_MID, 0, 84);
        ringingTime_ = CreateLabel(ringing_, fontClock, kColorText, "");
        lv_obj_align(ringingTime_, LV_ALIGN_TOP_MID, 0, 108);
        ringingDate_ = CreateLabel(ringing_, fontSmall, kColorMuted, "");
        lv_obj_align(ringingDate_, LV_ALIGN_TOP_MID, 0, 218);

        // Un grand bouton : "top" sa position, "background" sa couleur, "ink" celle du texte.
        auto createButton = [this](int top, uint32_t background, uint32_t pressed, uint32_t ink, const char* text,
                                   lv_event_cb_t handler) {
            lv_obj_t* button = CreateBox(ringing_, background, 16);
            lv_obj_set_size(button, kContentWidth, 56);
            lv_obj_set_pos(button, kMargin, top);
            lv_obj_set_style_bg_color(button, lv_color_hex(pressed), LV_STATE_PRESSED);
            lv_obj_add_flag(button, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_center(CreateLabel(button, fontTitle, ink, text));
            lv_obj_add_event_cb(button, handler, LV_EVENT_CLICKED, this);
        };
        createButton(kScreenHeight - 16 - 56 - 10 - 56, kColorAccent, kColorDonePressed, kColorBackground, "Arr\xC3\xAAter",
                     OnRingingStopClicked);
        createButton(kScreenHeight - 16 - 56, kColorTile, kColorTilePressed, kColorText, "Reporter de 10 minutes",
                     OnRingingSnoozeClicked);
    }

    void CompanionScreen::OnRingingStopClicked(lv_event_t* event)
    {
        // L'écran se referme tout de suite ; la sonnerie, elle, est arrêtée par le programme.
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        lv_obj_set_hidden(screen->ringing_, true);
        if (screen->ringingHandler_ != nullptr)
        {
            screen->ringingHandler_(screen->ringingStopIndex_);
        }
    }

    void CompanionScreen::OnRingingSnoozeClicked(lv_event_t* event)
    {
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        lv_obj_set_hidden(screen->ringing_, true);
        if (screen->ringingHandler_ != nullptr)
        {
            screen->ringingHandler_(screen->ringingSnoozeIndex_);
        }
    }

    void CompanionScreen::ShowRinging(const std::string& time, const std::string& date, TileHandler handler, int stopIndex,
                                      int snoozeIndex)
    {
        if (!started_)
        {
            return;
        }

        DisplayLock lock;
        ringingHandler_ = handler;
        ringingStopIndex_ = stopIndex;
        ringingSnoozeIndex_ = snoozeIndex;
        if (ringing_ == nullptr)
        {
            CreateRinging();
        }

        lv_label_set_text(ringingTime_, time.c_str());
        lv_label_set_text(ringingDate_, date.c_str());
        lv_obj_align(ringingTime_, LV_ALIGN_TOP_MID, 0, 108);
        lv_obj_align(ringingDate_, LV_ALIGN_TOP_MID, 0, 218);
        lv_obj_move_foreground(ringing_);   // devant tout : panneaux, horloge de veille
        lv_obj_set_hidden(ringing_, false);
        UpdateScene();
    }

    void CompanionScreen::HideRinging()
    {
        if (!started_ || ringing_ == nullptr)
        {
            return;
        }

        DisplayLock lock;
        lv_obj_set_hidden(ringing_, true);
        UpdateScene();
    }

    // -----------------------------------------------------------------------
    // Les messages
    // -----------------------------------------------------------------------
    namespace {
        // La mise en page, en points d'écran.
        constexpr int kMessageBubbleX = 20;        // la bulle : marge à gauche et à droite
        constexpr int kMessageBubbleY = 60;
        constexpr int kMessageBubblePadX = 20;     // marges intérieures de la bulle
        constexpr int kMessageBubblePadY = 22;
        constexpr int kMessageEye = 26;            // diamètre d'un œil du visage, sous la bulle
        constexpr int kMessageEyeGap = 36;         // du milieu de l'écran au centre d'un œil
        constexpr int kMessageSmile = 46;          // côté du carré qui porte le sourire
        constexpr int kMessageFaceBelow = 70;      // du bas de la bulle au centre des yeux
        constexpr int kMessageButtonHeight = 52;
        constexpr int kMessageButtonY = kScreenHeight - 24 - kMessageButtonHeight;
        constexpr int kMessageFaceMaxY = kMessageButtonY - 62;   // le sourire ne touche pas le bouton
        constexpr int kMessageCardHeight = kMessageButtonY - 16 - kPanelCardY;
        constexpr int kMessageBadge = 76;          // diamètre de la pastille d'une annonce
        constexpr uint32_t kColorError = 0xF0736B; // la pastille « échec »

// Un dessin : une carte carrée sous l'en-tête, la surface de tracé au milieu, la légende
// entre la carte et le bouton.
constexpr int kDrawingCardY = 56;
constexpr int kDrawingCard = kContentWidth;   // côté de la carte
constexpr int kDrawingSize = 280;             // côté de la surface de tracé
constexpr int kDrawingPen = 5;                // épaisseur du trait
constexpr int kDrawingPad = 4;                // marge intérieure : un trait au bord n'est pas rogné
constexpr int kDrawingLegendY = kDrawingCardY + kDrawingCard + 8;
constexpr int kDrawingTickMs = 30;            // un battement du tracé
constexpr int kDrawingTicks = 80;             // le dessin entier se trace en 80 battements (2,4 s)
// Les six couleurs proposées par la page web, dans le même ordre.
constexpr uint32_t kDrawingColors[6] = {kColorText, kColorAccent, kColorSelected, kColorOk, kColorError, kColorPressure};
    }

    std::string CompanionScreen::Printable(const std::string& text)
    {
        std::string printable;
        bool space = false;   // une espace attend d'être écrite (jamais en tête, jamais deux de suite)
        size_t position = 0;
        while (position < text.size())
        {
            const size_t start = position;
            const uint32_t letter = NextCodePoint(text, position);
            if (letter == ' ' || letter == '\n' || letter == '\r' || letter == '\t' || letter == 0xA0)
            {
                space = !printable.empty();
                continue;
            }
            if (!InFont(letter))
            {
                continue;   // un caractère que la police ne sait pas dessiner : retiré
            }
            if (space)
            {
                printable += ' ';
                space = false;
            }

            printable.append(text, start, position - start);
        }

        return printable;
    }

    void CompanionScreen::CreateMessage()
    {
        // Un panneau plein écran, qui ne se referme que par son bouton : un message ne doit
        // pas s'effacer parce qu'un doigt a frôlé l'écran.
        message_ = CreateBox(lv_screen_active(), kColorBackground, 0);
        lv_obj_set_size(message_, kScreenWidth, kScreenHeight);
        lv_obj_set_pos(message_, 0, 0);
        lv_obj_add_flag(message_, LV_OBJ_FLAG_CLICKABLE);

        // --- L'en-tête : ce que c'est à gauche, l'heure d'arrivée à droite ---
        messageHeader_ = CreateLabel(message_, fontTitle, kColorText, "");
        lv_obj_set_pos(messageHeader_, kMargin + 4, kSettingsHeaderY + 9);
        messageTime_ = CreateLabel(message_, fontSmall, kColorMuted, "");
        lv_obj_align(messageTime_, LV_ALIGN_TOP_RIGHT, -(kMargin + 4), kSettingsHeaderY + 13);

        // --- Un MOT : une bulle claire, le texte en sombre. Sa hauteur suit le texte
        // (LV_SIZE_CONTENT) ; sa pointe et le visage sont placés dessous à chaque affichage.
        messageBubble_ = CreateBox(message_, kColorText, 22);
        lv_obj_set_width(messageBubble_, kScreenWidth - 2 * kMessageBubbleX);
        lv_obj_set_height(messageBubble_, LV_SIZE_CONTENT);
        lv_obj_set_pos(messageBubble_, kMessageBubbleX, kMessageBubbleY);
        lv_obj_set_style_pad_hor(messageBubble_, kMessageBubblePadX, 0);
        lv_obj_set_style_pad_ver(messageBubble_, kMessageBubblePadY, 0);

        messageBubbleText_ = CreateLabel(messageBubble_, fontPhrase, kColorBackground, "");
        lv_obj_set_width(messageBubbleText_, kScreenWidth - 2 * kMessageBubbleX - 2 * kMessageBubblePadX);
        lv_label_set_long_mode(messageBubbleText_, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_align(messageBubbleText_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_line_space(messageBubbleText_, 4, 0);

        messageTail_ = CreateIcon(message_, iconTail, kColorText);

        // Le visage qui « dit » le mot : deux yeux et un sourire.
        for (lv_obj_t*& eye : messageEyes_)
        {
            eye = CreateBox(message_, kColorText, LV_RADIUS_CIRCLE);
            lv_obj_set_size(eye, kMessageEye, kMessageEye);
        }

        // Le sourire : un arc de LVGL réduit à son trait (angles : 0 à droite, 90 en bas).
        messageSmile_ = lv_arc_create(message_);
        lv_obj_set_size(messageSmile_, kMessageSmile, kMessageSmile);
        lv_obj_remove_style(messageSmile_, nullptr, LV_PART_KNOB);
        lv_obj_remove_style(messageSmile_, nullptr, LV_PART_INDICATOR);
        lv_obj_set_clickable(messageSmile_, false);
        lv_obj_set_style_arc_color(messageSmile_, lv_color_hex(kColorText), LV_PART_MAIN);
        lv_obj_set_style_arc_width(messageSmile_, 5, LV_PART_MAIN);
        lv_obj_set_style_arc_rounded(messageSmile_, true, LV_PART_MAIN);
        lv_arc_set_bg_angles(messageSmile_, 25, 155);

        // --- Une ANNONCE : une carte, une pastille de couleur, un titre, une précision ---
        messageCard_ = CreateBox(message_, kColorCard, 16);
        lv_obj_set_size(messageCard_, kContentWidth, kMessageCardHeight);
        lv_obj_set_pos(messageCard_, kMargin, kPanelCardY);

        messageBadge_ = CreateBox(messageCard_, kColorOk, LV_RADIUS_CIRCLE);
        lv_obj_set_size(messageBadge_, kMessageBadge, kMessageBadge);
        lv_obj_align(messageBadge_, LV_ALIGN_TOP_MID, 0, 44);
        messageBadgeIcon_ = CreateIcon(messageBadge_, iconBadges[0], kColorBackground);
        lv_obj_center(messageBadgeIcon_);

        messageTitle_ = CreateLabel(messageCard_, fontPhrase, kColorText, "");
        lv_obj_set_width(messageTitle_, kContentWidth - 32);
        lv_label_set_long_mode(messageTitle_, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_align(messageTitle_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_line_space(messageTitle_, 4, 0);
        lv_obj_align(messageTitle_, LV_ALIGN_TOP_MID, 0, 44 + kMessageBadge + 24);

        messageDetail_ = CreateLabel(messageCard_, fontLabel, kColorMuted, "");
        lv_obj_set_width(messageDetail_, kContentWidth - 32);
        lv_label_set_long_mode(messageDetail_, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_align(messageDetail_, LV_TEXT_ALIGN_CENTER, 0);

        // --- Le bouton « Vu » ---
        lv_obj_t* seen = lv_button_create(message_);
        lv_obj_remove_style_all(seen);
        lv_obj_set_size(seen, kContentWidth, kMessageButtonHeight);
        lv_obj_set_pos(seen, kMargin, kMessageButtonY);
        lv_obj_set_style_radius(seen, 14, 0);
        lv_obj_set_style_bg_opa(seen, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(seen, lv_color_hex(kColorAccent), 0);
        lv_obj_set_style_bg_color(seen, lv_color_hex(kColorDonePressed), LV_STATE_PRESSED);
        lv_obj_center(CreateLabel(seen, fontTitle, kColorBackground, "Vu"));
        lv_obj_add_event_cb(seen, OnMessageSeenClicked, LV_EVENT_CLICKED, this);
    }

    // La partie « dessin » du panneau, créée au premier dessin reçu : sa surface de tracé
    // occupe 157 Ko de PSRAM, inutile de les prendre pour qui n'envoie que des mots.
    void CompanionScreen::CreateDrawing()
    {
        messageDrawCard_ = CreateBox(message_, kColorCard, 16);
        lv_obj_set_size(messageDrawCard_, kDrawingCard, kDrawingCard);
        lv_obj_set_pos(messageDrawCard_, kMargin, kDrawingCardY);

        // Un canevas est une image dans laquelle on trace soi-même : ce qui y est tracé
        // reste, il suffit d'ajouter les segments au fur et à mesure. (Autant d'objets
        // « ligne » que de traits obligerait LVGL à tout redessiner à chaque battement.)
        messageDrawBuffer_ = lv_draw_buf_create(kDrawingSize, kDrawingSize, LV_COLOR_FORMAT_RGB565, 0);
        messageCanvas_ = lv_canvas_create(messageDrawCard_);
        if (messageDrawBuffer_ != nullptr)
        {
            lv_canvas_set_draw_buf(messageCanvas_, messageDrawBuffer_);
        }
        lv_obj_center(messageCanvas_);

        messageLegend_ = CreateLabel(message_, fontLabel, kColorText, "");
        lv_obj_set_width(messageLegend_, kContentWidth - 16);
        lv_label_set_long_mode(messageLegend_, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_align(messageLegend_, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(messageLegend_, kMargin + 8, kDrawingLegendY);
    }

    // Efface la surface et lance le tracé du dessin, du premier trait au dernier.
    void CompanionScreen::StartDrawing(const std::vector<MessageView::Stroke>& strokes)
    {
        drawingStrokes_ = strokes;
        drawingStroke_ = 0;
        drawingPoint_ = 0;
        if (messageDrawBuffer_ == nullptr)
        {
            return;   // pas de mémoire pour la surface : la légende seule sera montrée
        }

        lv_canvas_fill_bg(messageCanvas_, lv_color_hex(kColorCard), LV_OPA_COVER);

        // Un trait de n points fait n - 1 segments ; un point posé compte pour un.
        size_t segments = 0;
        for (const MessageView::Stroke& stroke : drawingStrokes_)
        {
            segments += std::max<size_t>(1, stroke.points.size() - 1);
        }
        drawingStep_ = std::max(1, static_cast<int>((segments + kDrawingTicks - 1) / kDrawingTicks));

        if (drawingTimer_ == nullptr)
        {
            drawingTimer_ = lv_timer_create(OnDrawingTimer, kDrawingTickMs, this);
        }
        lv_timer_resume(drawingTimer_);
    }

    void CompanionScreen::StopDrawing()
    {
        drawingStrokes_.clear();
        if (drawingTimer_ != nullptr)
        {
            lv_timer_pause(drawingTimer_);
        }
    }

    void CompanionScreen::OnDrawingTimer(lv_timer_t* timer)
    {
        // Tâche LVGL, verrou déjà pris.
        static_cast<CompanionScreen*>(lv_timer_get_user_data(timer))->DrawNextSegments();
    }

    // Un battement du tracé : ajoute quelques segments à la surface, là où le tracé en était.
    void CompanionScreen::DrawNextSegments()
    {
        // Du carré gradué de 0 à 255 aux points de la surface.
        const auto place = [](uint8_t value) {
            return static_cast<lv_value_precise_t>(kDrawingPad + value * (kDrawingSize - 1 - 2 * kDrawingPad) / 255);
        };

        // Pour tracer dans un canevas, on ouvre un « calque », on y dépose les tracés, puis
        // on le referme : c'est à ce moment que LVGL les reporte dans l'image.
        lv_layer_t layer;
        lv_canvas_init_layer(messageCanvas_, &layer);
        for (int count = 0; count < drawingStep_ && drawingStroke_ < drawingStrokes_.size(); count++)
        {
            const MessageView::Stroke& stroke = drawingStrokes_[drawingStroke_];
            const lv_color_t color = lv_color_hex(kDrawingColors[std::clamp(stroke.color, 0, 5)]);
            if (stroke.points.size() < 2)
            {
                // Un point posé : un disque de l'épaisseur du trait.
                if (!stroke.points.empty())
                {
                    lv_draw_rect_dsc_t dot;
                    lv_draw_rect_dsc_init(&dot);
                    dot.bg_color = color;
                    dot.radius = LV_RADIUS_CIRCLE;
                    const int x = static_cast<int>(place(stroke.points[0].x));
                    const int y = static_cast<int>(place(stroke.points[0].y));
                    const lv_area_t area = {x - kDrawingPen / 2 - 1, y - kDrawingPen / 2 - 1, x + kDrawingPen / 2 + 1,
                                            y + kDrawingPen / 2 + 1};
                    lv_draw_rect(&layer, &dot, &area);
                }
                drawingStroke_++;
                drawingPoint_ = 0;
                continue;
            }

            // Un segment, aux bouts arrondis : mis bout à bout, ils font un trait sans cassure.
            lv_draw_line_dsc_t line;
            lv_draw_line_dsc_init(&line);
            line.color = color;
            line.width = kDrawingPen;
            line.round_start = 1;
            line.round_end = 1;
            line.p1.x = place(stroke.points[drawingPoint_].x);
            line.p1.y = place(stroke.points[drawingPoint_].y);
            line.p2.x = place(stroke.points[drawingPoint_ + 1].x);
            line.p2.y = place(stroke.points[drawingPoint_ + 1].y);
            lv_draw_line(&layer, &line);

            drawingPoint_++;
            if (drawingPoint_ + 1 >= stroke.points.size())
            {
                drawingStroke_++;
                drawingPoint_ = 0;
            }
        }
        lv_canvas_finish_layer(messageCanvas_, &layer);

        if (drawingStroke_ >= drawingStrokes_.size())
        {
            lv_timer_pause(drawingTimer_);   // le dessin est entier
        }
    }

    void CompanionScreen::OnMessageSeenClicked(lv_event_t* event)
    {
        // Tâche LVGL, verrou déjà pris : on prévient, sans toucher à l'écran. C'est la
        // tâche principale qui montrera le message suivant, ou refermera le panneau.
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        if (screen->messageHandler_ != nullptr)
        {
            screen->messageHandler_(screen->messageIndex_);
        }
    }

    void CompanionScreen::ShowMessage(const MessageView& view, TileHandler onSeen, int index)
    {
        if (!started_)
        {
            return;
        }

        DisplayLock lock;
        messageHandler_ = onSeen;
        messageIndex_ = index;
        if (message_ == nullptr)
        {
            CreateMessage();
        }

        lv_label_set_text(messageHeader_, view.header.c_str());
        lv_label_set_text(messageTime_, view.time.c_str());

        // Trois aspects : un dessin, un mot dans sa bulle, une annonce dans sa carte.
        const bool drawing = !view.strokes.empty();
        const bool note = !drawing && view.badge == MessageView::Badge::None;
        if (drawing && messageDrawCard_ == nullptr)
        {
            CreateDrawing();
        }
        if (messageDrawCard_ != nullptr)
        {
            lv_obj_set_hidden(messageDrawCard_, !drawing);
            lv_obj_set_hidden(messageLegend_, !drawing);
        }
        lv_obj_set_hidden(messageBubble_, !note);
        lv_obj_set_hidden(messageTail_, !note);
        lv_obj_set_hidden(messageSmile_, !note);
        for (lv_obj_t* eye : messageEyes_)
        {
            lv_obj_set_hidden(eye, !note);
        }
        lv_obj_set_hidden(messageCard_, note || drawing);

        // Le panneau doit être visible AVANT de mesurer : LVGL ne calcule pas la taille
        // des objets cachés.
        const bool shown = !lv_obj_has_flag(message_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(message_);
        lv_obj_set_hidden(message_, false);

        if (drawing)
        {
            lv_label_set_text(messageLegend_, view.text.c_str());

            // Le même dessin déjà à l'écran (seul l'en-tête change, parce qu'un autre
            // message vient d'arriver derrière lui) : on ne le rejoue pas.
            if (!shown || view.strokes != drawingStrokes_)
            {
                StartDrawing(view.strokes);
            }
        }
        else
        {
            StopDrawing();
        }

        if (drawing)
        {
            // Rien d'autre à placer.
        }
        else if (note)
        {
            lv_label_set_text(messageBubbleText_, view.text.c_str());
            lv_obj_update_layout(messageBubble_);   // la bulle prend la hauteur de son texte
            const int bottom = kMessageBubbleY + lv_obj_get_height(messageBubble_);

            // La pointe, à cheval d'un point sur le bas de la bulle pour ne laisser aucun jour.
            lv_obj_set_pos(messageTail_, kScreenWidth / 2 - 12, bottom - 1);

            // Le visage, sous la bulle ; il ne descend pas jusqu'au bouton. Un message très
            // long donne une bulle si haute qu'il n'a plus sa place : il s'efface.
            const int eyesY = std::min(bottom + kMessageFaceBelow, kMessageFaceMaxY);
            const bool room = eyesY - kMessageEye / 2 >= bottom + 30;
            lv_obj_set_hidden(messageSmile_, !room);
            for (lv_obj_t* eye : messageEyes_)
            {
                lv_obj_set_hidden(eye, !room);
            }
            lv_obj_set_pos(messageEyes_[0], kScreenWidth / 2 - kMessageEyeGap - kMessageEye / 2, eyesY - kMessageEye / 2);
            lv_obj_set_pos(messageEyes_[1], kScreenWidth / 2 + kMessageEyeGap - kMessageEye / 2, eyesY - kMessageEye / 2);
            lv_obj_set_pos(messageSmile_, (kScreenWidth - kMessageSmile) / 2, eyesY + 6);
        }
        else
        {
            const int kind = view.badge == MessageView::Badge::Ok ? 0 : view.badge == MessageView::Badge::Error ? 1 : 2;
            constexpr uint32_t kBadgeColors[3] = {kColorOk, kColorError, kColorAccent};
            lv_obj_set_style_bg_color(messageBadge_, lv_color_hex(kBadgeColors[kind]), 0);
            lv_image_set_src(messageBadgeIcon_, &iconBadges[kind]);

            lv_label_set_text(messageTitle_, view.text.c_str());
            lv_label_set_text(messageDetail_, view.detail.c_str());
            // La précision se place sous le titre, dont la hauteur dépend du texte.
            lv_obj_update_layout(messageCard_);
            lv_obj_align_to(messageDetail_, messageTitle_, LV_ALIGN_OUT_BOTTOM_MID, 0, 12);
        }

        UpdateScene();   // la scène météo se met en pause

        // Écran atténué : le voile qui capte le doigt doit rester devant.
        if (standby_ && standbyCover_ != nullptr)
        {
            lv_obj_move_foreground(standbyCover_);
        }
    }

    void CompanionScreen::HideMessage()
    {
        if (!started_ || message_ == nullptr)
        {
            return;
        }

        DisplayLock lock;
        lv_obj_set_hidden(message_, true);
        StopDrawing();
        UpdateScene();   // la scène météo reprend
    }

    void CompanionScreen::SetFlipped(bool flipped)
    {
        if (!started_ || flipped == flipped_)
        {
            return;
        }

        // Verrou pris : LVGL ne dessine pas et ne lit pas le tactile pendant le changement.
        DisplayLock lock;
        if (!companion_display_set_flipped(flipped))
        {
            ESP_LOGE(TAG, "Le sens de l'ecran n'a pas pu etre change");
            return;
        }

        flipped_ = flipped;

        // La dalle garde l'ancienne image, rangée dans l'ancien sens : on demande à LVGL
        // de tout redessiner, l'écran et ce qui est posé par-dessus.
        lv_obj_invalidate(lv_screen_active());
        lv_obj_invalidate(lv_layer_top());
    }

    void CompanionScreen::SetBrightness(int percent)
    {
        settingBrightness_ = std::clamp(percent, kMinBrightness, 100);

        // Écran atténué ou éteint : la valeur est retenue, elle servira au réveil.
        if (started_ && !standby_)
        {
            bsp_display_brightness_set(settingBrightness_);
        }
    }

    // -----------------------------------------------------------------------
    // L'économie d'écran
    // -----------------------------------------------------------------------
    namespace {
        // La luminosité de l'écran atténué, en pour cent : assez pour lire l'heure dans
        // une pièce peu éclairée, très peu de courant.
        constexpr int kStandbyBrightness = 4;
    }

    void CompanionScreen::WakeBacklight()
    {
        standby_ = false;
        ApplyIdlePalette(false);   // l'horloge reprend ses couleurs habituelles
        bsp_display_brightness_set(settingBrightness_);
    }

    void CompanionScreen::OnStandbyPressed(lv_event_t* event)
    {
        // Tâche LVGL, verrou déjà pris. Le doigt vient de se poser : on rallume tout de
        // suite, sans attendre qu'il se relève. Le voile reste en place jusque-là, pour
        // que ce toucher n'atteigne rien de ce qui est dessous.
        static_cast<CompanionScreen*>(lv_event_get_user_data(event))->WakeBacklight();
    }

    void CompanionScreen::OnStandbyClicked(lv_event_t* event)
    {
        // Le doigt s'est relevé : on retire le voile et on prévient le programme.
        auto* screen = static_cast<CompanionScreen*>(lv_event_get_user_data(event));
        lv_obj_set_hidden(screen->standbyCover_, true);
        if (screen->standbyHandler_ != nullptr)
        {
            screen->standbyHandler_(screen->standbyIndex_);
        }
    }

    void CompanionScreen::EnterStandby(bool off, TileHandler onWake, int index)
    {
        if (!started_)
        {
            return;
        }

        DisplayLock lock;
        standbyHandler_ = onWake;
        standbyIndex_ = index;
        if (standbyCover_ == nullptr)
        {
            // Un objet nu, sans fond ni bordure : invisible, mais il reçoit le doigt.
            standbyCover_ = lv_obj_create(lv_screen_active());
            lv_obj_remove_style_all(standbyCover_);
            lv_obj_set_size(standbyCover_, kScreenWidth, kScreenHeight);
            lv_obj_set_pos(standbyCover_, 0, 0);
            lv_obj_add_flag(standbyCover_, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(standbyCover_, OnStandbyPressed, LV_EVENT_PRESSED, this);
            lv_obj_add_event_cb(standbyCover_, OnStandbyClicked, LV_EVENT_CLICKED, this);
        }

        lv_obj_move_foreground(standbyCover_);
        lv_obj_set_hidden(standbyCover_, false);
        UpdateScene();   // la scène météo se met en pause ou reprend
        standby_ = true;
        ApplyIdlePalette(true);    // écran atténué : l'horloge passe en couleurs vives
        bsp_display_brightness_set(off ? 0 : kStandbyBrightness);
    }

    void CompanionScreen::LeaveStandby()
    {
        if (!started_ || standbyCover_ == nullptr)
        {
            return;
        }

        DisplayLock lock;
        lv_obj_set_hidden(standbyCover_, true);
        UpdateScene();   // la scène météo se met en pause ou reprend
        if (standby_)
        {
            WakeBacklight();
        }
    }

    // -----------------------------------------------------------------------
    // Copie d'écran. LVGL sait redessiner un objet (ici l'écran entier, avec tout
    // ce qu'il contient) dans un tableau de pixels en mémoire plutôt que sur la
    // dalle : c'est lv_snapshot_take. Chaque pixel tient sur 16 bits (RGB565 :
    // 5 bits de rouge, 6 de vert, 5 de bleu), soit 300 Ko pour 320 x 480.
    //
    // Envoyer 300 Ko par le port série prendrait une demi-minute. Or une interface
    // est faite de grands aplats : on compresse en « plages » (RLE, run-length
    // encoding). Au lieu de répéter mille fois le même pixel, on écrit « mille fois
    // ce pixel ». Une plage = 3 octets : la longueur moins un (0 à 255), puis les
    // deux octets du pixel.
    //
    // Le tout part en texte hexadécimal, par lignes « ECRAN|nom|numéro|octets » : le
    // script du PC ne garde que ces lignes, même si d'autres logs s'intercalent, et
    // le numéro lui permet de voir qu'une ligne s'est perdue. Une courte pause toutes
    // les huit lignes laisse au port série le temps de vider son tampon.
    // -----------------------------------------------------------------------
    bool CompanionScreen::WriteScreenshot(const char* name)
    {
        if (!started_)
        {
            return false;
        }

        // 1. La photo, verrou pris : personne ne doit modifier l'écran pendant le dessin.
        lv_draw_buf_t* image = nullptr;
        {
            DisplayLock lock;
            image = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_RGB565);
        }

        if (image == nullptr)
        {
            ESP_LOGW(TAG, "Copie d'ecran : memoire insuffisante");
            return false;
        }

        // 2. L'envoi, verrou rendu : l'écran continue de vivre pendant ces secondes.
        const int width = static_cast<int>(image->header.w);
        const int height = static_cast<int>(image->header.h);
        const int stride = static_cast<int>(image->header.stride);   // octets par ligne de l'image
        printf("ECRAN_DEBUT|%s|%d|%d\n", name, width, height);

        constexpr int kBytesPerLine = 96;          // octets par ligne de log (192 caractères)
        static const char kHex[] = "0123456789abcdef";
        char text[kBytesPerLine * 2 + 1];
        int used = 0;                              // octets déjà écrits dans la ligne en cours
        int total = 0;                             // octets envoyés en tout (contrôle côté PC)
        int lines = 0;                             // lignes déjà envoyées : le numéro de la suivante

        // Envoie la ligne en cours, avec son numéro.
        const auto send = [&]() {
            text[used * 2] = '\0';
            printf("ECRAN|%s|%d|%s\n", name, lines, text);
            lines++;
            used = 0;
            if (lines % 8 == 0)
            {
                fflush(stdout);
                vTaskDelay(pdMS_TO_TICKS(20));
            }
        };

        // Ajoute un octet à la ligne en cours ; la ligne part quand elle est pleine.
        const auto put = [&](uint8_t value) {
            text[used * 2] = kHex[value >> 4];
            text[used * 2 + 1] = kHex[value & 0x0F];
            used++;
            total++;
            if (used == kBytesPerLine)
            {
                send();
            }
        };

        uint16_t current = 0;   // le pixel de la plage en cours
        int length = 0;         // sa longueur (0 : aucune plage commencée)
        const auto flush = [&]() {
            if (length > 0)
            {
                put(static_cast<uint8_t>(length - 1));
                put(static_cast<uint8_t>(current & 0xFF));
                put(static_cast<uint8_t>(current >> 8));
                length = 0;
            }
        };

        for (int y = 0; y < height; y++)
        {
            // Le début de la ligne y. (stride peut dépasser width * 2 : LVGL aligne les lignes.)
            const uint8_t* row = image->data + static_cast<size_t>(y) * static_cast<size_t>(stride);
            for (int x = 0; x < width; x++)
            {
                const uint16_t pixel = static_cast<uint16_t>(row[x * 2] | (row[x * 2 + 1] << 8));
                if (length > 0 && pixel == current && length < 256)
                {
                    length++;
                }
                else
                {
                    flush();
                    current = pixel;
                    length = 1;
                }
            }
        }

        flush();
        if (used > 0)
        {
            send();
        }

        printf("ECRAN_FIN|%s|%d\n", name, total);

        {
            DisplayLock lock;
            lv_draw_buf_destroy(image);
        }

        return true;
    }

} // namespace companion::ui
