// ============================================================================
// WeatherService.h — La météo du lieu où se trouve la carte
// ============================================================================
// Deux services web gratuits, sans compte ni clé :
//   1. ipwho.is     : « où suis-je ? ». Il déduit une position approximative
//                     (à l'échelle d'une ville) de l'adresse IP publique de la box.
//                     Replis : un second service (geojs.io), puis la dernière
//                     position obtenue, gardée en mémoire permanente.
//   2. open-meteo   : « quel temps fait-il à cette position ? ».
// Les deux répondent en JSON, par HTTPS.
//
// Limites à connaître :
//   - la position vient du fournisseur d'accès : elle peut désigner une ville
//     voisine, voire lointaine (connexion 4G, VPN). Suffisant pour la météo.
//   - les deux services voient l'adresse IP publique de la box, comme tout site web.
//
// Le résultat est gardé en mémoire dix minutes : dix appuis de suite sur la
// tuile ne font qu'une requête.
// ============================================================================
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace companion::wifi {

    // Ce que le compagnon retient de la météo.
    struct Weather
    {
        std::string kind;      // l'un des six mots appris par le modèle : soleil, nuages, pluie, neige, orage, brouillard
        int temperature = 0;   // degrés Celsius, arrondis à l'entier
        bool isDay = true;     // fait-il jour à cet endroit ? (donné par le service météo)
    };

    // --- Petites fonctions de lecture de JSON (publiques pour pouvoir être essayées) ---
    // ESP-IDF 6 ne fournit plus de lecteur JSON d'office, et nous n'avons besoin que de
    // retrouver la valeur qui suit « "clé": » : ces deux fonctions suffisent.
    // (≈ JsonDocument.RootElement.GetProperty(key), en beaucoup plus naïf.)
    bool JsonNumber(std::string_view json, std::string_view key, double& value);
    bool JsonBool(std::string_view json, std::string_view key, bool& value);
    bool JsonString(std::string_view json, std::string_view key, std::string& value);

    // Lit le tableau de nombres qui suit « "clé":[ » (par exemple "temperature_2m":[1.2,1.6]).
    // Écrit au plus "capacity" nombres dans "values" et renvoie combien ont été lus.
    // Une case « null » (valeur manquante) arrête la lecture.
    int JsonNumberArray(std::string_view json, std::string_view key, double* values, int capacity);

    // --- Les prévisions ---

    // Une journée de prévision.
    struct ForecastDay
    {
        const char* kind = "";   // l'un des six mots : soleil, nuages, pluie, neige, orage, brouillard
        int low = 0;             // température minimale, degrés
        int high = 0;            // température maximale, degrés
        int rainPercent = 0;     // probabilité de pluie la plus forte de la journée, de 0 à 100
    };

    // Les prévisions : heure par heure pour les 24 prochaines heures, puis jour par jour.
    struct Forecast
    {
        static constexpr int kHours = 24;
        static constexpr int kDays = 3;

        int hourCount = 0;                 // nombre d'heures remplies (24 en temps normal)
        int firstHour = 0;                 // l'heure locale du premier point (0 à 23)
        int temperatureTenths[kHours] = {};   // dixièmes de degré : 12 = 1,2 degré
        int rainPercent[kHours] = {};      // probabilité de pluie, de 0 à 100

        int dayCount = 0;                  // nombre de jours remplis (3 en temps normal)
        ForecastDay days[kDays];           // days[0] = aujourd'hui
    };

    // Traduit un code météo international (« code WMO ») en l'un des six mots du modèle.
    const char* WeatherKindFromWmoCode(int code);

    class WeatherService
    {
    public:
        // Durée de validité d'une météo déjà obtenue.
        static constexpr int64_t kCacheMicros = 10LL * 60 * 1000 * 1000;

        // Rend la météo actuelle. Interroge le réseau si la dernière réponse a plus de dix
        // minutes (1 à 3 secondes), sinon répond tout de suite. Renvoie false si le réseau
        // ou l'un des services ne répond pas ; Failures() augmente alors de un.
        bool Get(Weather& weather);

        // La dernière météo obtenue, SANS interroger le réseau, quel que soit son âge.
        // Renvoie false s'il n'y en a jamais eu.
        bool Last(Weather& weather) const;

        // Les prévisions du lieu : 24 heures et 3 jours. Interroge Internet, sauf si les
        // dernières ont moins de 30 minutes. Renvoie false sans réseau ou sans réponse.
        // (Ne touche pas à Failures() : ce compteur ne concerne que l'outil du modèle.)
        static constexpr int64_t kForecastCacheMicros = 30LL * 60 * 1000 * 1000;
        bool GetForecast(Forecast& forecast);

        // Nombre d'échecs depuis le démarrage : permet à l'appelant de savoir si la météo
        // a manqué pendant une demande, même quand c'est le modèle qui a appelé l'outil.
        int Failures() const { return failures_; }

        // Oublie la position (à appeler quand la carte change de réseau).
        void ForgetLocation();

        // Le nom du lieu auquel la météo correspond (« Paris »), tel que le service de
        // localisation l'a donné. Vide s'il est inconnu.
        const std::string& City() const { return city_; }

        // Depuis combien de secondes la météo en mémoire a été obtenue. -1 s'il n'y en a pas.
        int AgeSeconds() const;

        // Le décalage du lieu par rapport à l'heure universelle, en secondes (3600 en hiver
        // à Paris, 7200 en été). Open-Meteo le donne avec la météo : il sert à l'horloge.
        // "known" dit s'il a déjà été obtenu.
        // Donne le décalage horaire du lieu quand la météo ne peut pas le faire (carte
        // sans Internet : c'est alors le téléphone qui le fournit). La prochaine météo
        // reçue le remplacera.
        void SetUtcOffset(int seconds)
        {
            utcOffsetSeconds_ = seconds;
            utcOffsetKnown_ = true;
        }

        int UtcOffsetSeconds() const { return utcOffsetSeconds_; }
        bool UtcOffsetKnown() const { return utcOffsetKnown_; }

    private:
        bool hasLocation_ = false;
        double latitude_ = 0;
        double longitude_ = 0;
        std::string city_;

        int utcOffsetSeconds_ = 0;
        bool utcOffsetKnown_ = false;

        bool hasWeather_ = false;
        Weather weather_;
        int64_t weatherMicros_ = 0;   // l'heure (horloge de la carte) de la dernière météo obtenue
        int failures_ = 0;

        bool Locate();
        void SaveLocation() const;
        bool LoadLocation();
        bool Fetch();

        bool hasForecast_ = false;
        Forecast forecast_;
        int64_t forecastMicros_ = 0;   // l'heure des dernières prévisions obtenues
        bool FetchForecast();
    };

} // namespace companion::wifi
