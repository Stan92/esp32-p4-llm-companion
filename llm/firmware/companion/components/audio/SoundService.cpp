// ============================================================================
// SoundService.cpp — Les sons de la carte
// ============================================================================
#include "SoundService.h"

#include <cstdio>   // printf : les lignes SON| du journal
#include <span>

#include "bsp/esp-bsp.h"        // bsp_audio_codec_speaker_init : la puce audio de la carte
#include "esp_codec_dev.h"      // esp_codec_dev_open / write / close : envoyer des échantillons
#include "esp_heap_caps.h"      // heap_caps_malloc : mémoire en PSRAM
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "ToneSynth.h"

namespace companion::audio {

    namespace {
        const char* TAG = "audio";

        // --- Les mélodies ---
        // Fréquences des notes (en hertz) : do5 = 523, mi5 = 659, sol5 = 784, do6 = 1047,
        // la4 = 440, fa5 = 698. Une fréquence de 0 est un silence. Durées en millisecondes.
        // Chaque mélodie commence par un court silence : il laisse à l'amplificateur le
        // temps de s'allumer, sinon le début de la première note est mangé.
        constexpr Note kPomodoroDone[] = {{0, 60}, {523, 160}, {659, 160}, {784, 160}, {1047, 420}};
        constexpr Note kAirAlert[] = {{0, 60}, {698, 180}, {0, 40}, {523, 300}};
        constexpr Note kFeedback[] = {{0, 60}, {784, 140}};
        // Le réveil : l'accord de do majeur monte (mi5, sol5, do6, mi6), une respiration,
        // puis la phrase redescend et se pose sur le do6 (ré6 = 1175, mi6 = 1319).
        constexpr Note kAlarm[] = {{0, 60},     {659, 170},  {784, 170}, {1047, 170}, {1319, 340},
                                   {0, 110},    {1175, 170}, {1047, 170}, {784, 170}, {1047, 480}};

        // La plus longue mélodie (le réveil) dure un peu plus de deux secondes : on en prévoit trois.
        constexpr size_t kBufferSamples = 3 * ToneSynth::kSampleRate;

        // Deux sons en attente au plus.
        constexpr int kQueueLength = 2;

        std::span<const Note> MelodyFor(Sound sound)
        {
            switch (sound)
            {
            case Sound::PomodoroDone: return kPomodoroDone;
            case Sound::AirAlert:     return kAirAlert;
            case Sound::Alarm:        return kAlarm;
            default:                  return kFeedback;   // Sound::Feedback
            }
        }

        const char* NameOf(Sound sound)
        {
            switch (sound)
            {
            case Sound::PomodoroDone: return "pomodoro";
            case Sound::AirAlert:     return "alerte air";
            case Sound::Alarm:        return "reveil";
            default:                  return "essai du volume";   // Sound::Feedback
            }
        }
    }

    bool SoundService::Init()
    {
        if (ready_)
        {
            return true;
        }

        // La puce audio. Le pilote de la carte règle au passage la liaison I2S (les fils
        // qui portent les échantillons) : un seul canal, 16 bits, 22 050 Hz.
        esp_codec_dev_handle_t codec = bsp_audio_codec_speaker_init();
        if (codec == nullptr)
        {
            ESP_LOGW(TAG, "Puce audio indisponible : pas de son");
            return false;
        }

        // Les échantillons vont en PSRAM : 88 Ko, trop pour la RAM interne.
        buffer_ = static_cast<int16_t*>(heap_caps_malloc(kBufferSamples * sizeof(int16_t), MALLOC_CAP_SPIRAM));
        QueueHandle_t queue = xQueueCreate(kQueueLength, sizeof(Sound));
        if (buffer_ == nullptr || queue == nullptr)
        {
            ESP_LOGW(TAG, "Memoire insuffisante pour le son");
            return false;
        }

        codec_ = codec;
        queue_ = queue;

        // La tâche du son : priorité 4 (juste sous celle du LLM), 4 Ko de pile, sans cœur
        // imposé. Elle dort presque tout le temps, en attente dans la file.
        if (xTaskCreate(Task, "son", 4 * 1024, this, 4, nullptr) != pdPASS)
        {
            ESP_LOGW(TAG, "Tache du son non creee");
            return false;
        }

        ready_ = true;
        ESP_LOGI(TAG, "Son pret (volume %d)", volume_.load());
        return true;
    }

    void SoundService::Play(Sound sound)
    {
        if (!ready_ || volume_ == 0)
        {
            return;   // pas de haut-parleur, ou son coupé dans les réglages
        }

        // Délai d'attente 0 : si la file est pleine, on abandonne sans bloquer.
        xQueueSend(static_cast<QueueHandle_t>(queue_), &sound, 0);
    }

    void SoundService::SetVolume(int volume)
    {
        volume_ = volume < 0 ? 0 : volume > 100 ? 100 : volume;
    }

    void SoundService::Task(void* self)
    {
        auto* service = static_cast<SoundService*>(self);
        while (true)
        {
            // portMAX_DELAY : la tâche dort ici tant que la file est vide.
            Sound sound;
            if (xQueueReceive(static_cast<QueueHandle_t>(service->queue_), &sound, portMAX_DELAY) == pdTRUE)
            {
                service->PlayNow(sound);
            }
        }
    }

    void SoundService::PlayNow(Sound sound)
    {
        auto codec = static_cast<esp_codec_dev_handle_t>(codec_);
        const int64_t start = esp_timer_get_time();

        // 1. Fabriquer les échantillons de la mélodie.
        const size_t samples = ToneSynth::Render(MelodyFor(sound), kAmplitude, std::span<int16_t>(buffer_, kBufferSamples));

        // 2. Ouvrir la sortie : on annonce le format des échantillons. L'amplificateur
        //    s'allume ici, et s'éteint à la fermeture : entre deux sons, pas de souffle.
        esp_codec_dev_sample_info_t format = {};
        format.sample_rate = ToneSynth::kSampleRate;
        format.channel = 1;            // un seul canal (mono)
        format.bits_per_sample = 16;   // des int16_t
        int result = esp_codec_dev_open(codec, &format);
        if (result == ESP_CODEC_DEV_OK)
        {
            esp_codec_dev_set_out_vol(codec, volume_);

            // 3. Envoyer. L'appel ne rend la main que lorsque tout est parti : c'est lui
            //    qui dure le temps de la mélodie. La longueur est en OCTETS (2 par échantillon).
            result = esp_codec_dev_write(codec, buffer_, static_cast<int>(samples * sizeof(int16_t)));

            // Les derniers échantillons sont encore en route : on leur laisse le temps de
            // sortir avant d'éteindre l'amplificateur.
            vTaskDelay(pdMS_TO_TICKS(120));
            esp_codec_dev_close(codec);
        }

        if (result == ESP_CODEC_DEV_OK)
        {
            played_ = played_ + 1;
        }

        printf("SON|%s|%u echantillons|%d ms|%s\n", NameOf(sound), static_cast<unsigned>(samples),
               static_cast<int>((esp_timer_get_time() - start) / 1000), result == ESP_CODEC_DEV_OK ? "ok" : "ECHEC");
    }

} // namespace companion::audio
