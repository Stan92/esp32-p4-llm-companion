// ============================================================================
// ClockService.cpp — Synchronisation de l'horloge (SNTP) et mise en forme
// ============================================================================
#include "ClockService.h"

#include <cstdio>   // snprintf
#include <ctime>    // time, gmtime_r : les fonctions de date du C
#include <sys/time.h>   // settimeofday : régler l'horloge du système

#include "esp_log.h"
#include "esp_netif_sntp.h"   // le client de temps d'ESP-IDF

namespace companion::wifi {

    namespace {

        const char* TAG = "wifi.horloge";

        // Toute date postérieure à ce repère (1er janvier 2024, en secondes depuis 1970)
        // prouve que l'horloge a été réglée.
        constexpr time_t kPlausibleEpoch = 1704067200;

        // Les noms abrégés, à notre façon (la bibliothèque C ne connaît que l'anglais).
        // Les accents sont écrits en UTF-8 : « é » = C3 A9, « û » = C3 BB.
        const char* const kDays[] = {"Dim", "Lun", "Mar", "Mer", "Jeu", "Ven", "Sam"};
        const char* const kMonths[] = {"Janv", "F\xC3\xA9vr", "Mars", "Avr", "Mai", "Juin",
                                       "Juil", "Ao\xC3\xBBt", "Sept", "Oct", "Nov", "D\xC3\xA9" "c"};

    } // namespace

    void ClockService::Start()
    {
        if (started_)
        {
            return;
        }

        // « pool.ntp.org » désigne un ensemble mondial de serveurs de temps bénévoles.
        esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
        const esp_err_t error = esp_netif_sntp_init(&config);
        if (error != ESP_OK)
        {
            ESP_LOGW(TAG, "Synchronisation de l'heure impossible : %s", esp_err_to_name(error));
            return;
        }

        started_ = true;
        ESP_LOGI(TAG, "Synchronisation de l'heure lancee");
    }

    void ClockService::SetManually(uint32_t epochSeconds)
    {
        // timeval : des secondes et des millionièmes de seconde. nullptr : pas de fuseau
        // horaire, l'horloge du système reste en heure universelle.
        timeval now = {};
        now.tv_sec = static_cast<time_t>(epochSeconds);
        settimeofday(&now, nullptr);
        ESP_LOGI(TAG, "Heure reglee a la main");
    }

    bool ClockService::IsSet() const
    {
        // time(nullptr) = le nombre de secondes écoulées depuis le 1er janvier 1970 (UTC).
        return time(nullptr) > kPlausibleEpoch;
    }

    // Découpe l'heure locale en jour, mois, heure… Fonction interne aux trois mises en forme.
    static struct tm LocalParts(int utcOffsetSeconds)
    {
        // On ajoute le décalage aux secondes, puis on découpe comme si c'était de l'heure
        // universelle : le résultat est l'heure locale.
        const time_t local = time(nullptr) + utcOffsetSeconds;
        struct tm parts = {};
        gmtime_r(&local, &parts);
        return parts;
    }

    std::string ClockService::FormatDate(int utcOffsetSeconds) const
    {
        if (!IsSet())
        {
            return "";
        }

        // tm_wday : 0 = dimanche ; tm_mon : 0 = janvier ; tm_mday : le jour du mois.
        const struct tm parts = LocalParts(utcOffsetSeconds);
        char text[24];
        snprintf(text, sizeof(text), "%s %d %s", kDays[parts.tm_wday], parts.tm_mday, kMonths[parts.tm_mon]);
        return text;
    }

    std::string ClockService::FormatTime(int utcOffsetSeconds) const
    {
        if (!IsSet())
        {
            return "";
        }

        const struct tm parts = LocalParts(utcOffsetSeconds);
        char text[8];
        snprintf(text, sizeof(text), "%02d:%02d", parts.tm_hour, parts.tm_min);
        return text;
    }

    int ClockService::SecondsOfDay(int utcOffsetSeconds) const
    {
        if (!IsSet())
        {
            return -1;
        }

        const struct tm parts = LocalParts(utcOffsetSeconds);
        return parts.tm_hour * 3600 + parts.tm_min * 60 + parts.tm_sec;
    }

    std::string ClockService::DayName(int utcOffsetSeconds, int daysAhead) const
    {
        if (!IsSet())
        {
            return "";
        }

        // tm_wday va de 0 (dimanche) à 6 ; le reste de la division par 7 fait reboucler la semaine.
        const struct tm parts = LocalParts(utcOffsetSeconds);
        return kDays[(parts.tm_wday + daysAhead) % 7];
    }

    std::string ClockService::Format(int utcOffsetSeconds) const
    {
        if (!IsSet())
        {
            return "";
        }

        // U+00B7 (« · », le point médian) s'écrit C2 B7 en UTF-8.
        return FormatDate(utcOffsetSeconds) + " \xC2\xB7 " + FormatTime(utcOffsetSeconds);
    }

} // namespace companion::wifi
