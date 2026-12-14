// ============================================================================
// SoundService.h — Les sons de la carte
// ============================================================================
// La carte a un petit haut-parleur, piloté par une puce audio (ES8311). Ce
// service joue de courtes mélodies pour signaler un événement : la fin d'un
// Pomodoro, une alerte sur l'air.
//
// Jouer un son prend du temps (une demi-seconde à une seconde) : la carte doit
// envoyer les échantillons au rythme où le haut-parleur les consomme. Pour ne
// pas retenir l'appelant, le service a SA PROPRE TÂCHE :
//
//   Play(son)  →  dépose le numéro du son dans une file, et rend la main aussitôt
//   la tâche   →  attend dans la file, fabrique le signal, l'envoie au haut-parleur
//
// C'est le même schéma que la file des demandes du LLM (≈ un Channel<T> lu par
// une tâche de fond en C#).
// ============================================================================
#pragma once

#include <atomic>   // std::atomic : une variable partagée entre tâches sans verrou
#include <cstdint>

namespace companion::audio {

    // Les sons que la carte sait jouer.
    enum class Sound
    {
        PomodoroDone,   // le Pomodoro est terminé : quatre notes, plus posées
        AirAlert,       // alerte sur l'air : deux notes douces
        Feedback,       // une note brève : fait entendre le volume pendant qu'on le règle
        Message,        // un message vient d'arriver : deux notes qui montent
        Giggle,         // le visage rit : cinq notes vives qui montent
        Grumble,        // le visage boude : deux notes graves qui descendent
        Alarm,          // le réveil : un air d'une douzaine de secondes, que l'appelant relance tant qu'il sonne
    };

    class SoundService
    {
    public:
        // Le volume de départ, de 0 (muet) à 100. Il se change ensuite par SetVolume().
        static constexpr int kVolume = 60;

        // La force du signal fabriqué, de 0.0 à 1.0. Sous 1.0 pour un son plus doux.
        static constexpr float kAmplitude = 0.6f;

        // Prépare la puce audio et lance la tâche. Renvoie false si l'audio est
        // indisponible : Play() est alors sans effet, et le reste de la carte marche.
        bool Init();

        bool IsReady() const { return ready_; }

        // Demande à jouer un son. Rend la main tout de suite ; si deux sons sont déjà
        // en attente, la demande est abandonnée (mieux vaut un son de moins qu'une file
        // de sons en retard).
        void Play(Sound sound);

        // Coupe le son en cours (en un cinquième de seconde) et oublie ceux qui attendaient.
        // Sert au réveil : sa mélodie est longue, elle doit se taire dès qu'on le lui dit.
        void Stop();

        // true pendant qu'un son est joué ou attend de l'être.
        bool Busy() const { return busy_; }

        // Change le volume, de 0 (muet : Play() ne joue plus rien) à 100. Le nouveau
        // volume vaut dès le prochain son. Peut être appelée depuis n'importe quelle tâche.
        void SetVolume(int volume);
        int Volume() const { return volume_; }

        // Nombre de sons joués jusqu'au bout depuis le démarrage (pour les essais).
        uint32_t PlayedCount() const { return played_; }

    private:
        bool ready_ = false;
        void* codec_ = nullptr;       // la puce audio (esp_codec_dev_handle_t)
        void* queue_ = nullptr;       // la file des sons à jouer (QueueHandle_t)
        int16_t* buffer_ = nullptr;   // les échantillons du son en cours (PSRAM)
        volatile uint32_t played_ = 0;
        std::atomic<int> volume_{kVolume};   // lu par la tâche du son, écrit par les autres
        std::atomic<bool> stop_{false};      // demande de se taire, lue par la tâche du son
        std::atomic<bool> busy_{false};      // un son est demandé ou en cours

        static void Task(void* self);   // le corps de la tâche
        void PlayNow(Sound sound);      // fabrique et envoie un son (dans la tâche)
    };

} // namespace companion::audio
