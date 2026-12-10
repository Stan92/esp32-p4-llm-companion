// ============================================================================
// WeatherScene.h — La scène météo animée, en haut de la carte
// ============================================================================
// Quand la réponse affichée est celle de la météo, le visage laisse sa place à un
// petit paysage animé : un ciel, des collines, et selon le temps un soleil dont les
// rayons tournent, des nuages qui passent, de la pluie, de la neige, un éclair ou
// des bancs de brouillard. La nuit, le ciel s'assombrit et la lune apparaît, avec
// la forme qu'elle a ce soir-là.
//
// Tout est fait d'aplats de couleur que LVGL déplace, fait tourner ou rend plus ou
// moins transparents : pas d'image de fond, pas de vidéo. Les formes (nuage, lune,
// collines...) viennent de WeatherSprites.h, généré sur le PC par tools\gen_sprites.py.
//
// Cette classe ne prend pas le verrou de LVGL : c'est CompanionScreen, qui la
// possède, qui le prend avant de l'appeler.
// ============================================================================
#pragma once

#include <cstdint>

// Déclaration anticipée : ce fichier n'a besoin que du NOM du type, pas de LVGL entier.
struct _lv_obj_t;
typedef struct _lv_obj_t lv_obj_t;

namespace companion::ui {

    // Les six ciels, un par mot de météo connu du compagnon.
    enum class Sky
    {
        Clear,    // « soleil » : ciel dégagé
        Clouds,   // « nuages »
        Rain,     // « pluie »
        Snow,     // « neige »
        Storm,    // « orage »
        Fog,      // « brouillard »
    };

    // Ce qu'il faut savoir pour dessiner la scène.
    struct WeatherSceneSpec
    {
        Sky sky = Sky::Clear;
        bool night = false;
        int moonPhase = 4;   // de 0 à 7 : 0 = nouvelle lune, 2 = premier quartier, 4 = pleine lune, 6 = dernier quartier

        // Le compilateur écrit la comparaison champ par champ (≈ un record en C#).
        bool operator==(const WeatherSceneSpec&) const = default;
    };

    // La phase de la lune à un instant donné (secondes depuis le 1er janvier 1970, UTC),
    // de 0 à 7. Aucun réseau n'est nécessaire : la lune refait le même cycle tous les
    // 29,53 jours, il suffit de compter depuis une nouvelle lune connue. Précision : une
    // demi-journée environ, invisible sur un dessin de cette taille.
    int MoonPhaseIndex(int64_t epochSeconds);

    class WeatherScene
    {
    public:
        static constexpr int kWidth = 296;    // toute la largeur de la carte
        static constexpr int kHeight = 122;

        // Prépare la scène, vide et cachée, dans le coin haut gauche de « parent » (la carte).
        // cornerColor : la couleur de ce qui entoure la carte. La carte a des coins arrondis,
        // la scène non : deux petits caches de cette couleur arrondissent ses coins du haut.
        void Create(lv_obj_t* parent, uint32_t cornerColor);

        // Dessine la scène et lance ses animations. Sans effet si la même scène est déjà là.
        void Show(const WeatherSceneSpec& spec);

        // Efface la scène et arrête toutes ses animations : plus rien n'est redessiné.
        void Clear();

        bool Visible() const { return visible_; }

    private:
        lv_obj_t* root_ = nullptr;      // le rectangle du ciel ; tout le reste est dedans
        lv_obj_t* flash_ = nullptr;     // orage : le voile blanc qui illumine le ciel
        lv_obj_t* bolt_ = nullptr;      // orage : l'éclair
        uint32_t cornerColor_ = 0;
        bool visible_ = false;
        WeatherSceneSpec spec_;

        void AddStars();
        void AddMoon(int centerX, int centerY, int phase);
        void AddSun(int centerX, int centerY, bool rays, int opacityPercent);
        void AddHills();
        void AddClouds();
        void AddRain(int count);
        void AddSnow();
        void AddStorm();
        void AddFog();
        void AddCorners();

        // Appelée par LVGL à chaque image de l'orage : règle l'éclair et le voile.
        static void AnimateStorm(void* scene, int32_t elapsedMs);
    };

} // namespace companion::ui
