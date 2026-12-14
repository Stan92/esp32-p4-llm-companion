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
        constexpr Note kMessage[] = {{0, 60}, {659, 110}, {0, 30}, {988, 240}};
        constexpr Note kGiggle[] = {{0, 60}, {784, 60}, {0, 25}, {988, 60}, {0, 25}, {880, 60}, {0, 25}, {1175, 60}, {0, 25}, {1319, 110}};
        constexpr Note kGrumble[] = {{0, 60}, {196, 160}, {0, 40}, {156, 280}};
        // Le réveil : « When the Saints Go Marching In », air traditionnel de La
        // Nouvelle-Orléans, en do majeur (ré5 = 587). Les durées se comptent en temps :
        // kBeat millisecondes par temps, la mesure en compte quatre. Une note tenue est
        // raccourcie d'un demi-temps de silence quand la même note revient juste après.
        constexpr int kBeat = 190;
        constexpr int kDo = 523, kRe = 587, kMi = 659, kFa = 698, kSol = 784;
        constexpr Note kAlarm[] = {
            {0, 60},
            // Les trois premières phrases partent des trois mêmes notes.
            {kDo, kBeat}, {kMi, kBeat}, {kFa, kBeat}, {kSol, 4 * kBeat}, {0, kBeat},
            {kDo, kBeat}, {kMi, kBeat}, {kFa, kBeat}, {kSol, 4 * kBeat}, {0, kBeat},
            {kDo, kBeat}, {kMi, kBeat}, {kFa, kBeat}, {kSol, 2 * kBeat}, {kMi, 2 * kBeat},
            {kDo, 2 * kBeat}, {kMi, 2 * kBeat}, {kRe, 4 * kBeat}, {0, kBeat},
            // La seconde moitié redescend, remonte au sol, puis conclut sur le do.
            {kMi, kBeat - 20}, {0, 20}, {kMi, kBeat}, {kRe, kBeat}, {kDo, 3 * kBeat - 20}, {0, 20}, {kDo, kBeat},
            {kMi, 2 * kBeat}, {kSol, 2 * kBeat - 20}, {0, 20}, {kSol, kBeat}, {kFa, 3 * kBeat}, {0, 2 * kBeat},
            {kMi, kBeat}, {kFa, kBeat}, {kSol, 2 * kBeat}, {kMi, 2 * kBeat},
            {kDo, 2 * kBeat}, {kRe, 2 * kBeat}, {kDo, 4 * kBeat}};

        // La plus longue mélodie (le réveil) dure douze secondes : on en prévoit quatorze
        // (600 Ko, en PSRAM).
        constexpr size_t kBufferSamples = 14 * ToneSynth::kSampleRate;

        // Un son part vers le haut-parleur par tranches d'un cinquième de seconde : entre
        // deux tranches, on regarde si l'on a demandé le silence.
        constexpr size_t kChunkSamples = ToneSynth::kSampleRate / 5;

        // Deux sons en attente au plus.
        constexpr int kQueueLength = 2;

        std::span<const Note> MelodyFor(Sound sound)
        {
            switch (sound)
            {
            case Sound::PomodoroDone: return kPomodoroDone;
            case Sound::AirAlert:     return kAirAlert;
            case Sound::Message:      return kMessage;
            case Sound::Giggle:       return kGiggle;
            case Sound::Grumble:      return kGrumble;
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
            case Sound::Message:      return "message";
            case Sound::Giggle:       return "rire";
            case Sound::Grumble:      return "bouderie";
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
        if (xQueueSend(static_cast<QueueHandle_t>(queue_), &sound, 0) == pdTRUE)
        {
            busy_ = true;
        }
    }

    void SoundService::Stop()
    {
        if (!ready_)
        {
            return;
        }

        xQueueReset(static_cast<QueueHandle_t>(queue_));   // les sons en attente sont oubliés
        stop_ = true;                                      // celui qui joue s'arrête à sa prochaine tranche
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
        stop_ = false;   // une demande de silence visait le son précédent, pas celui-ci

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

            // 3. Envoyer, tranche par tranche. Chaque appel ne rend la main que lorsque sa
            //    tranche est partie : la boucle dure le temps de la mélodie, sauf si l'on
            //    demande le silence en route. La longueur est en OCTETS (2 par échantillon).
            for (size_t sent = 0; sent < samples && result == ESP_CODEC_DEV_OK && !stop_; sent += kChunkSamples)
            {
                const size_t count = samples - sent < kChunkSamples ? samples - sent : kChunkSamples;
                result = esp_codec_dev_write(codec, buffer_ + sent, static_cast<int>(count * sizeof(int16_t)));
            }

            // Les derniers échantillons sont encore en route : on leur laisse le temps de
            // sortir avant d'éteindre l'amplificateur.
            vTaskDelay(pdMS_TO_TICKS(120));
            esp_codec_dev_close(codec);
        }

        if (result == ESP_CODEC_DEV_OK)
        {
            played_ = played_ + 1;
        }

        // Plus rien n'attend dans la file : le service est de nouveau libre.
        busy_ = uxQueueMessagesWaiting(static_cast<QueueHandle_t>(queue_)) > 0;

        printf("SON|%s|%u echantillons|%d ms|%s\n", NameOf(sound), static_cast<unsigned>(samples),
               static_cast<int>((esp_timer_get_time() - start) / 1000), result == ESP_CODEC_DEV_OK ? "ok" : "ECHEC");
    }

} // namespace companion::audio
