// ============================================================================
// WeatherService.cpp — Position par l'adresse IP, puis météo par Open-Meteo
// ============================================================================
#include "WeatherService.h"

#include <algorithm> // std::min
#include <cmath>     // std::lround
#include <cstdio>    // snprintf
#include <cstring>   // strcmp
#include <cstdlib>   // strtod

#include "esp_crt_bundle.h"    // les certificats des autorités reconnues, pour vérifier les sites HTTPS
#include "esp_http_client.h"   // le client HTTP d'ESP-IDF (≈ HttpClient)
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"

namespace companion::wifi {

    namespace {

        const char* TAG = "wifi.meteo";

        // Mémoire permanente : la dernière position obtenue, en centièmes de degré.
        constexpr const char* kNamespace = "companion";
        constexpr const char* kLatitudeKey = "loc_lat";
        constexpr const char* kLongitudeKey = "loc_lon";
        constexpr const char* kCityKey = "loc_city";

        // Taille maximale d'une réponse acceptée. Les deux services répondent en 1 Ko environ.
        constexpr size_t kMaxBody = 4096;

        // Appelée par le client HTTP à chaque étape de la requête. Seule l'arrivée d'un
        // morceau de réponse nous intéresse : on l'ajoute à la chaîne passée dans user_data.
        esp_err_t OnHttpEvent(esp_http_client_event_t* event)
        {
            if (event->event_id == HTTP_EVENT_ON_DATA && event->user_data != nullptr)
            {
                auto* body = static_cast<std::string*>(event->user_data);
                if (body->size() + event->data_len <= kMaxBody)
                {
                    body->append(static_cast<const char*>(event->data), event->data_len);
                }
            }

            return ESP_OK;
        }

        // Requête GET. Renvoie true si le serveur a répondu « 200 OK » ; "body" reçoit la réponse.
        bool HttpGet(const char* url, std::string& body)
        {
            body.clear();

            esp_http_client_config_t config = {};
            config.url = url;
            config.timeout_ms = 8000;
            config.event_handler = OnHttpEvent;
            config.user_data = &body;
            // HTTPS : vérifier le certificat du site avec le lot d'autorités fourni par ESP-IDF.
            // Sans cette ligne, la connexion chiffrée serait refusée.
            config.crt_bundle_attach = esp_crt_bundle_attach;

            esp_http_client_handle_t client = esp_http_client_init(&config);
            if (client == nullptr)
            {
                return false;
            }

            // perform = envoyer la requête et lire toute la réponse (bloquant).
            const esp_err_t error = esp_http_client_perform(client);
            const int status = esp_http_client_get_status_code(client);
            esp_http_client_cleanup(client);

            if (error != ESP_OK || status != 200)
            {
                ESP_LOGW(TAG, "Requete echouee : %s, statut HTTP %d", esp_err_to_name(error), status);
                return false;
            }

            return true;
        }

        // Position du premier caractère de la valeur qui suit « "key": », ou npos.
        size_t FindValue(std::string_view json, std::string_view key)
        {
            const std::string pattern = "\"" + std::string(key) + "\":";
            size_t position = json.find(pattern);
            if (position == std::string_view::npos)
            {
                return position;
            }

            position += pattern.size();
            while (position < json.size() && json[position] == ' ')
            {
                position++;
            }

            return position;
        }

    } // namespace

    bool JsonNumber(std::string_view json, std::string_view key, double& value)
    {
        const size_t position = FindValue(json, key);
        if (position == std::string_view::npos || position >= json.size())
        {
            return false;
        }

        // Certains services écrivent les nombres entre guillemets ("48.85") : on saute le guillemet.
        const size_t start = json[position] == '"' ? position + 1 : position;

        // strtod veut une chaîne terminée par un zéro : on recopie les caractères du nombre.
        std::string digits;
        for (size_t i = start; i < json.size() && digits.size() < 24; i++)
        {
            const char c = json[i];
            if ((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.' || c == 'e' || c == 'E')
            {
                digits += c;
            }
            else
            {
                break;
            }
        }

        if (digits.empty())
        {
            return false;   // la valeur n'est pas un nombre (texte entre guillemets, null…)
        }

        char* end = nullptr;
        value = std::strtod(digits.c_str(), &end);
        return end != digits.c_str();
    }

    bool JsonBool(std::string_view json, std::string_view key, bool& value)
    {
        const size_t position = FindValue(json, key);
        if (position == std::string_view::npos)
        {
            return false;
        }

        if (json.substr(position, 4) == "true")
        {
            value = true;
            return true;
        }

        if (json.substr(position, 5) == "false")
        {
            value = false;
            return true;
        }

        return false;
    }

    bool JsonString(std::string_view json, std::string_view key, std::string& value)
    {
        size_t position = FindValue(json, key);
        if (position == std::string_view::npos || position >= json.size() || json[position] != '"')
        {
            return false;   // absente, ou pas un texte (null, nombre…)
        }

        value.clear();
        for (position++; position < json.size() && value.size() < 64; position++)
        {
            const char c = json[position];
            if (c == '"')
            {
                return true;   // guillemet fermant : le texte est complet
            }

            if (c != '\\' || position + 1 >= json.size())
            {
                value += c;    // caractère ordinaire (les accents en UTF-8 passent tels quels)
                continue;
            }

            // Séquence d'échappement. « \uXXXX » donne un caractère par son numéro (un « é »
            // peut être écrit \u00e9) : on le réécrit en UTF-8. Les autres rendent le caractère suivant.
            const char next = json[++position];
            if (next != 'u' || position + 4 >= json.size())
            {
                value += next;
                continue;
            }

            const unsigned code = static_cast<unsigned>(std::strtoul(std::string(json.substr(position + 1, 4)).c_str(), nullptr, 16));
            position += 4;
            if (code < 0x80)
            {
                value += static_cast<char>(code);
            }
            else if (code < 0x800)
            {
                value += static_cast<char>(0xC0 | (code >> 6));
                value += static_cast<char>(0x80 | (code & 0x3F));
            }
            else
            {
                value += static_cast<char>(0xE0 | (code >> 12));
                value += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                value += static_cast<char>(0x80 | (code & 0x3F));
            }
        }

        return false;   // texte jamais fermé
    }

    // En dessous de cette probabilité de précipitations (en %), un jour n'est pas annoncé
    // comme pluvieux ou neigeux. C'est le seuil à partir duquel le modèle a appris à
    // parler d'un risque de pluie : les deux affichages restent ainsi cohérents.
    static constexpr int kLikelyRainPercent = 30;

    const char* WeatherKindFromWmoCode(int code)
    {
        // Codes de l'Organisation météorologique mondiale, tels qu'Open-Meteo les rend.
        if (code <= 1)
        {
            return "soleil";       // 0 ciel dégagé, 1 peu nuageux
        }

        if (code <= 3)
        {
            return "nuages";       // 2 partiellement nuageux, 3 couvert
        }

        if (code == 45 || code == 48)
        {
            return "brouillard";
        }

        if ((code >= 71 && code <= 77) || code == 85 || code == 86)
        {
            return "neige";        // chutes et averses de neige
        }

        if (code >= 95)
        {
            return "orage";        // 95 orage, 96 et 99 orage avec grêle
        }

        if (code >= 51 && code <= 82)
        {
            return "pluie";        // bruine, pluie, pluie verglaçante, averses
        }

        return "nuages";           // code inattendu : le mot le plus neutre
    }

    // -----------------------------------------------------------------------
    // « Où suis-je ? » — trois sources, de la meilleure à la moins bonne :
    //   1. ipwho.is ;
    //   2. geojs.io, un second service du même genre, si le premier est muet ;
    //   3. la dernière position obtenue, gardée en mémoire permanente.
    // Si les trois échouent (premier démarrage sans aucun service joignable), il n'y a
    // pas de météo : mieux vaut le dire que d'annoncer le temps d'un lieu choisi au hasard.
    // -----------------------------------------------------------------------
    bool WeatherService::Locate()
    {
        // Les deux services, et pour le premier le champ « success » qu'il faut vérifier.
        struct Source
        {
            const char* name;
            const char* url;
            bool hasSuccessField;
        };
        static const Source kSources[] = {
            {"ipwho.is", "https://ipwho.is/", true},
            {"geojs.io", "https://get.geojs.io/v1/ip/geo.json", false},
        };

        for (const Source& source : kSources)
        {
            std::string body;
            // Sans adresse dans l'URL, le service répond pour l'adresse de celui qui appelle.
            if (!HttpGet(source.url, body))
            {
                continue;   // service muet : au suivant
            }

            bool success = true;
            double latitude = 0;
            double longitude = 0;
            const bool readable = (!source.hasSuccessField || (JsonBool(body, "success", success) && success)) &&
                                  JsonNumber(body, "latitude", latitude) && JsonNumber(body, "longitude", longitude);
            // Une position (0 ; 0) est en plein océan : c'est la réponse d'un service qui ne sait pas.
            const bool plausible = latitude >= -90 && latitude <= 90 && longitude >= -180 && longitude <= 180 &&
                                   !(latitude == 0 && longitude == 0);
            if (!readable || !plausible)
            {
                ESP_LOGW(TAG, "Reponse de %s inutilisable", source.name);
                continue;
            }

            latitude_ = latitude;
            longitude_ = longitude;
            // Le nom du lieu : les deux services l'appellent « city ». S'il manque, on fera sans.
            if (!JsonString(body, "city", city_))
            {
                city_.clear();
            }

            hasLocation_ = true;
            SaveLocation();
            // La position elle-même n'est pas écrite dans les logs.
            ESP_LOGI(TAG, "Position obtenue par %s", source.name);
            return true;
        }

        if (LoadLocation())
        {
            hasLocation_ = true;
            ESP_LOGW(TAG, "Services de localisation muets : derniere position connue reprise");
            return true;
        }

        ESP_LOGW(TAG, "Position inconnue");
        return false;
    }

    void WeatherService::SaveLocation() const
    {
        nvs_handle_t handle = 0;
        if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK)
        {
            return;
        }

        // La NVS ne garde pas de nombres à virgule : on enregistre des centièmes de degré.
        nvs_set_i32(handle, kLatitudeKey, static_cast<int32_t>(std::lround(latitude_ * 100)));
        nvs_set_i32(handle, kLongitudeKey, static_cast<int32_t>(std::lround(longitude_ * 100)));
        nvs_set_str(handle, kCityKey, city_.c_str());
        nvs_commit(handle);
        nvs_close(handle);
    }

    bool WeatherService::LoadLocation()
    {
        nvs_handle_t handle = 0;
        if (nvs_open(kNamespace, NVS_READONLY, &handle) != ESP_OK)
        {
            return false;
        }

        int32_t latitude = 0;
        int32_t longitude = 0;
        const bool ok = nvs_get_i32(handle, kLatitudeKey, &latitude) == ESP_OK &&
                        nvs_get_i32(handle, kLongitudeKey, &longitude) == ESP_OK;
        char city[65] = {};
        size_t citySize = sizeof(city);
        const bool hasCity = nvs_get_str(handle, kCityKey, city, &citySize) == ESP_OK;
        nvs_close(handle);
        if (ok)
        {
            latitude_ = latitude / 100.0;
            longitude_ = longitude / 100.0;
            city_ = hasCity ? city : "";
        }

        return ok;
    }

    bool WeatherService::Fetch()
    {
        // Deux décimales suffisent (un kilomètre environ).
        // « timezone=auto » : le service ajoute le décalage horaire du lieu à sa réponse.
        // « is_day » : 1 s'il fait jour à cet endroit, 0 s'il fait nuit.
        char url[184];
        snprintf(url, sizeof(url),
                 "https://api.open-meteo.com/v1/forecast?latitude=%.2f&longitude=%.2f&current=temperature_2m,weather_code,is_day&timezone=auto",
                 latitude_, longitude_);

        std::string body;
        if (!HttpGet(url, body))
        {
            return false;
        }

        // La réponse contient DEUX objets avec les mêmes clés : « current_units » (les unités,
        // du texte) puis « current » (les valeurs). On ne lit que ce qui suit « "current":{ ».
        const size_t current = body.find("\"current\":{");
        if (current == std::string::npos)
        {
            ESP_LOGW(TAG, "Reponse meteo inutilisable");
            return false;
        }

        const std::string_view values = std::string_view(body).substr(current);
        double temperature = 0;
        double code = 0;
        if (!JsonNumber(values, "temperature_2m", temperature) || !JsonNumber(values, "weather_code", code))
        {
            ESP_LOGW(TAG, "Reponse meteo incomplete");
            return false;
        }

        // Le décalage horaire du lieu, au début de la réponse (hors de « current »).
        double offset = 0;
        if (JsonNumber(body, "utc_offset_seconds", offset))
        {
            utcOffsetSeconds_ = static_cast<int>(offset);
            utcOffsetKnown_ = true;
        }

        weather_.kind = WeatherKindFromWmoCode(static_cast<int>(code));
        weather_.temperature = static_cast<int>(std::lround(temperature));

        // Jour ou nuit. Si le service ne le dit pas, on garde « jour ».
        double day = 1;
        JsonNumber(values, "is_day", day);
        weather_.isDay = day != 0;
        weatherMicros_ = esp_timer_get_time();
        hasWeather_ = true;
        ESP_LOGI(TAG, "Meteo obtenue : %s, %d degres (code %d)", weather_.kind.c_str(), weather_.temperature,
                 static_cast<int>(code));
        return true;
    }

    bool WeatherService::Get(Weather& weather)
    {
        const bool fresh = hasWeather_ && esp_timer_get_time() - weatherMicros_ < kCacheMicros;
        if (!fresh)
        {
            if ((!hasLocation_ && !Locate()) || !Fetch())
            {
                failures_++;
                return false;
            }
        }

        weather = weather_;
        return true;
    }

    void WeatherService::ForgetLocation()
    {
        hasLocation_ = false;
        hasWeather_ = false;
        city_.clear();
    }

    int JsonNumberArray(std::string_view json, std::string_view key, double* values, int capacity)
    {
        size_t position = FindValue(json, key);
        if (position == std::string_view::npos || position >= json.size() || json[position] != '[')
        {
            return 0;   // la clé est absente, ou sa valeur n'est pas un tableau
        }

        position++;   // on entre dans le tableau, juste après le crochet
        int count = 0;
        while (count < capacity && position < json.size() && json[position] != ']')
        {
            // strtod lit un nombre et dit où il s'est arrêté. Il lui faut une chaîne terminée
            // par un zéro : on recopie les caractères du nombre (24 au plus).
            char digits[25];
            size_t length = 0;
            while (position < json.size() && length < sizeof(digits) - 1 && json[position] != ',' && json[position] != ']')
            {
                digits[length++] = json[position++];
            }

            digits[length] = 0;
            char* end = nullptr;
            const double value = std::strtod(digits, &end);
            if (end == digits)
            {
                break;   // pas un nombre (« null ») : on s'arrête là
            }

            values[count++] = value;
            if (position < json.size() && json[position] == ',')
            {
                position++;   // on passe la virgule
            }
        }

        return count;
    }

    bool WeatherService::FetchForecast()
    {
        // Une seule requête pour les deux tableaux :
        //   hourly + forecast_hours=24 : les 24 prochaines heures, à partir de l'heure en cours ;
        //   daily + forecast_days=3    : aujourd'hui, demain, après-demain.
        char url[320];
        snprintf(url, sizeof(url),
                 "https://api.open-meteo.com/v1/forecast?latitude=%.2f&longitude=%.2f"
                 "&hourly=temperature_2m,precipitation_probability&forecast_hours=24"
                 "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max"
                 "&forecast_days=3&timezone=auto",
                 latitude_, longitude_);

        std::string body;
        if (!HttpGet(url, body))
        {
            return false;
        }

        // Comme pour la météo du moment, chaque partie existe en double : « hourly_units »
        // (les unités) puis « hourly » (les valeurs). On ne lit que ce qui suit « "hourly":{ ».
        const size_t hourlyAt = body.find("\"hourly\":{");
        const size_t dailyAt = body.find("\"daily\":{");
        if (hourlyAt == std::string::npos || dailyAt == std::string::npos)
        {
            ESP_LOGW(TAG, "Previsions inutilisables");
            return false;
        }

        const std::string_view hourly = std::string_view(body).substr(hourlyAt, dailyAt > hourlyAt ? dailyAt - hourlyAt : std::string::npos);
        const std::string_view daily = std::string_view(body).substr(dailyAt);

        Forecast forecast;

        // --- Heure par heure ---
        double temperatures[Forecast::kHours];
        double rains[Forecast::kHours];
        const int temperatureCount = JsonNumberArray(hourly, "temperature_2m", temperatures, Forecast::kHours);
        const int rainCount = JsonNumberArray(hourly, "precipitation_probability", rains, Forecast::kHours);
        forecast.hourCount = temperatureCount < rainCount ? temperatureCount : rainCount;
        for (int i = 0; i < forecast.hourCount; i++)
        {
            forecast.temperatureTenths[i] = static_cast<int>(std::lround(temperatures[i] * 10));
            forecast.rainPercent[i] = static_cast<int>(std::lround(rains[i]));
        }

        // L'heure du premier point : les dates sont écrites "2026-12-07T13:00", l'heure est
        // donc aux positions 11 et 12 de la première date du tableau « time ».
        const size_t timeAt = hourly.find("\"time\":[\"");
        if (timeAt != std::string_view::npos && timeAt + 9 + 13 <= hourly.size())
        {
            const std::string_view first = hourly.substr(timeAt + 9, 13);
            forecast.firstHour = (first[11] - '0') * 10 + (first[12] - '0');
        }

        // --- Jour par jour ---
        double codes[Forecast::kDays];
        double highs[Forecast::kDays];
        double lows[Forecast::kDays];
        double dayRains[Forecast::kDays];
        int days = JsonNumberArray(daily, "weather_code", codes, Forecast::kDays);
        days = std::min(days, JsonNumberArray(daily, "temperature_2m_max", highs, Forecast::kDays));
        days = std::min(days, JsonNumberArray(daily, "temperature_2m_min", lows, Forecast::kDays));
        days = std::min(days, JsonNumberArray(daily, "precipitation_probability_max", dayRains, Forecast::kDays));
        forecast.dayCount = days;
        for (int i = 0; i < days; i++)
        {
            forecast.days[i].kind = WeatherKindFromWmoCode(static_cast<int>(codes[i]));
            forecast.days[i].high = static_cast<int>(std::lround(highs[i]));
            forecast.days[i].low = static_cast<int>(std::lround(lows[i]));
            forecast.days[i].rainPercent = static_cast<int>(std::lround(dayRains[i]));

            // Le service rend parfois deux informations qui se contredisent pour le même
            // jour : un code « pluie » (ou « neige ») avec une probabilité de précipitations
            // nulle. Annoncer « il pleuvra » à côté de « 0 % » serait absurde : sous le seuil
            // où l'on conseille de se méfier de la pluie, on retient un ciel couvert.
            // (strcmp compare deux textes C : 0 = identiques.)
            const char* kind = forecast.days[i].kind;
            const bool precipitation = strcmp(kind, "pluie") == 0 || strcmp(kind, "neige") == 0;
            if (precipitation && forecast.days[i].rainPercent < kLikelyRainPercent)
            {
                forecast.days[i].kind = "nuages";
            }
        }

        if (forecast.hourCount < 2 || forecast.dayCount < 1)
        {
            ESP_LOGW(TAG, "Previsions incompletes : %d heure(s), %d jour(s)", forecast.hourCount, forecast.dayCount);
            return false;
        }

        forecast_ = forecast;
        forecastMicros_ = esp_timer_get_time();
        hasForecast_ = true;
        ESP_LOGI(TAG, "Previsions obtenues : %d heures, %d jours", forecast.hourCount, forecast.dayCount);
        return true;
    }

    bool WeatherService::GetForecast(Forecast& forecast)
    {
        const bool fresh = hasForecast_ && esp_timer_get_time() - forecastMicros_ < kForecastCacheMicros;
        if (!fresh)
        {
            // Sans position connue, on la cherche d'abord (comme pour la météo du moment).
            // En cas d'échec, d'anciennes prévisions valent mieux que rien : on les garde
            // tant qu'elles couvrent encore quelques heures (moins de 3 heures d'âge).
            if ((!hasLocation_ && !Locate()) || !FetchForecast())
            {
                const bool usable = hasForecast_ && esp_timer_get_time() - forecastMicros_ < 3LL * 3600 * 1000 * 1000;
                if (!usable)
                {
                    return false;
                }
            }
        }

        forecast = forecast_;
        return true;
    }

    bool WeatherService::Last(Weather& weather) const
    {
        if (!hasWeather_)
        {
            return false;
        }

        weather = weather_;
        return true;
    }

    int WeatherService::AgeSeconds() const
    {
        return hasWeather_ ? static_cast<int>((esp_timer_get_time() - weatherMicros_) / 1000000) : -1;
    }

} // namespace companion::wifi
