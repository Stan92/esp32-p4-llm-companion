// ============================================================================
// EnvironmentService.cpp — L'ambiance de la pièce, mesurée régulièrement
// ============================================================================
#include "EnvironmentService.h"

#include <cmath>   // std::lround : arrondi au plus proche

#include "esp_log.h"
#include "esp_timer.h"   // esp_timer_get_time() : microsecondes depuis le démarrage

namespace companion::sensors {

    namespace {

        const char* TAG = "sensors.ambiance";

        // Même espace de noms NVS que les notes et le Wi-Fi. Clés limitées à 15 caractères.
        constexpr const char* kNamespace = "companion";
        constexpr const char* kBaselineKey = "air_base";

        constexpr int64_t kMicrosPerSecond = 1000000;

        // La référence n'est réécrite en mémoire permanente qu'une fois par heure au plus,
        // et seulement si elle a bougé de plus de 5 % : la flash s'use à chaque écriture.
        constexpr int64_t kSaveEveryMicros = 3600 * kMicrosPerSecond;
        constexpr float kSaveIfMovedBy = 0.05f;

        // Une mesure hors de ces bornes est une erreur de lecture, pas une vraie valeur
        // (ce sont les limites de fonctionnement de la puce).
        constexpr float kMinPlausibleCelsius = -40.0f;
        constexpr float kMaxPlausibleCelsius = 85.0f;

    } // namespace

    bool EnvironmentService::Init(i2c_master_bus_handle_t bus)
    {
        if (!sensor_.Init(bus))
        {
            return false;
        }

        // La référence « air propre » de la session précédente, si elle existe. Elle est
        // gardée en ohms entiers (nvs_get_u32 : un entier non signé de 32 bits).
        nvsOpened_ = nvs_open(kNamespace, NVS_READWRITE, &nvs_) == ESP_OK;
        uint32_t stored = 0;
        if (nvsOpened_ && nvs_get_u32(nvs_, kBaselineKey, &stored) == ESP_OK)
        {
            savedBaseline_ = static_cast<float>(stored);
            estimator_.SetBaseline(savedBaseline_);
        }

        savedAt_ = esp_timer_get_time();
        ESP_LOGI(TAG, "Capteur pret, reference d'air propre : %.0f ohms", savedBaseline_);
        return true;
    }

    bool EnvironmentService::Tick()
    {
        if (!sensor_.IsReady())
        {
            return false;
        }

        const int64_t now = esp_timer_get_time();

        if (!measuring_)
        {
            // Temps de lancer une mesure ? (La toute première part tout de suite.)
            if (triggeredAt_ != 0 && now - triggeredAt_ < kPeriodSeconds * kMicrosPerSecond)
            {
                return false;
            }

            triggeredAt_ = now;
            measuring_ = sensor_.Trigger(ambient_);
            return false;
        }

        // Une mesure est en cours : le résultat est-il prêt ?
        if (now - triggeredAt_ < Bme680::kMeasureMilliseconds * 1000)
        {
            return false;
        }

        measuring_ = false;
        Bme680Reading reading;
        if (!sensor_.Read(reading) ||
            reading.temperature < kMinPlausibleCelsius || reading.temperature > kMaxPlausibleCelsius)
        {
            // Mesure manquée : rien ne change, la prochaine viendra à la période suivante.
            return false;
        }

        const float temperature = reading.temperature + kTemperatureOffset;
        last_.temperature = static_cast<int>(std::lround(temperature));
        last_.temperatureTenths = static_cast<int>(std::lround(temperature * 10.0f));
        last_.humidity = static_cast<int>(std::lround(reading.humidity));
        ambient_ = last_.temperature;

        // La pression : gardée pour l'affichage, et donnée au baromètre, qui range lui-même
        // ses moyennes et écarte une valeur aberrante. Son horloge est le temps écoulé
        // depuis le démarrage, qui ne recule jamais.
        last_.pressureHpa = reading.pressurePa / 100.0f;
        barometer_.Add(now / kMicrosPerSecond, reading.pressurePa);

        // Le gaz n'est pris en compte que si la plaque était bien à température.
        if (reading.gasValid)
        {
            last_.gasOhms = reading.gasOhms;
            last_.air = estimator_.Update(reading.gasOhms);
            SaveBaselineIfNeeded(now);
        }

        hasReading_ = true;
        lastReadingAt_ = now;
        return true;
    }

    int EnvironmentService::AgeSeconds() const
    {
        if (!hasReading_)
        {
            return -1;
        }

        return static_cast<int>((esp_timer_get_time() - lastReadingAt_) / kMicrosPerSecond);
    }

    bool EnvironmentService::Get(Environment& environment)
    {
        const int age = AgeSeconds();
        if (age < 0 || age > kMaxAgeSeconds)
        {
            failures_++;
            return false;
        }

        environment = last_;
        return true;
    }

    void EnvironmentService::SaveBaselineIfNeeded(int64_t now)
    {
        const float baseline = estimator_.Baseline();
        if (!nvsOpened_ || baseline <= 0.0f || now - savedAt_ < kSaveEveryMicros)
        {
            return;
        }

        savedAt_ = now;   // qu'on écrive ou non, on ne revient pas avant une heure

        // La référence a-t-elle assez bougé pour mériter une écriture ?
        const float moved = savedBaseline_ > 0.0f ? (baseline - savedBaseline_) / savedBaseline_ : 1.0f;
        if (moved > -kSaveIfMovedBy && moved < kSaveIfMovedBy)
        {
            return;
        }

        // Deux temps, comme pour les notes : préparer l'écriture, puis la valider.
        if (nvs_set_u32(nvs_, kBaselineKey, static_cast<uint32_t>(baseline)) == ESP_OK && nvs_commit(nvs_) == ESP_OK)
        {
            savedBaseline_ = baseline;
            ESP_LOGI(TAG, "Reference d'air propre enregistree : %.0f ohms", baseline);
        }
    }

} // namespace companion::sensors
