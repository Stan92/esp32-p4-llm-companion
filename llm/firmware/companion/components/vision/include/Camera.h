// ============================================================================
// Camera.h — La caméra de la carte, vue comme une source d'images en gris
// ============================================================================
// La carte porte un capteur OV5647 relié par « MIPI-CSI » (le câble plat rapide
// des caméras). Le pilote d'Espressif (esp_video) l'expose à la manière de Linux :
// un « fichier » /dev/video0 que l'on ouvre, puis des commandes (ioctl) pour
// régler le format, démarrer le flux et prendre une image.
//
// Cette classe cache tout cela derrière quatre méthodes. Elle rend des images
// en NIVEAUX DE GRIS (un octet par point, 0 = noir, 255 = blanc), deux fois plus
// petites que celles du capteur : c'est ce dont un décodeur de code QR a besoin.
//
// Comparaison C# : une classe qui enveloppe un handle natif (≈ FileStream autour
// d'un descripteur de fichier), avec Start/Stop à la place de using/Dispose.
// ============================================================================
#pragma once

#include <cstddef>
#include <cstdint>

namespace companion::vision {

    class Camera
    {
    public:
        // Nombre de tampons d'image prêtés au pilote. Deux suffisent : pendant que
        // nous lisons l'un, le capteur remplit l'autre.
        static constexpr int kBufferCount = 2;

        // Met la caméra en route. À appeler APRÈS le démarrage de l'écran : la caméra
        // se commande par le même bus I2C que le tactile, et c'est l'écran qui l'ouvre.
        // Renvoie false (avec un log) si quelque chose manque ; la carte continue sans caméra.
        bool Start();

        // Arrête le flux d'images. Start() peut être rappelé ensuite.
        void Stop();

        bool IsRunning() const { return running_; }

        // Taille des images rendues par Grab (la moitié de celle du capteur dans chaque sens).
        int Width() const { return width_ / 2; }
        int Height() const { return height_ / 2; }

        // Prend l'image la plus récente et l'écrit en gris dans "destination", qui doit
        // contenir au moins Width() * Height() octets. Ligne par ligne, de haut en bas.
        bool Grab(uint8_t* destination, size_t capacity);

    private:
        int fd_ = -1;              // le « descripteur » de /dev/video0 (≈ un handle) ; -1 = fermé
        bool initialized_ = false; // esp_video_init n'est appelé qu'une fois dans la vie du programme
        bool running_ = false;
        int width_ = 0;            // taille des images du capteur
        int height_ = 0;
        uint8_t* buffers_[kBufferCount] = {};  // tampons en PSRAM, alloués une fois, jamais rendus
        size_t bufferSize_ = 0;

        bool Open();
        bool QueueBuffers();
    };

} // namespace companion::vision
