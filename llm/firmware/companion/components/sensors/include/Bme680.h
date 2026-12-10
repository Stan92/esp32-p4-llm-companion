// ============================================================================
// Bme680.h — Le pilote du capteur BME680 (dialogue par le bus I2C)
// ============================================================================
// La puce se présente comme une suite de cases mémoire numérotées, les
// « registres ». Tout le dialogue tient en deux gestes :
//   - ÉCRIRE un octet dans un registre, pour la régler ou lui donner un ordre ;
//   - LIRE un ou plusieurs registres, pour récupérer une mesure.
//
// La puce dort en permanence. Une mesure se fait en deux temps :
//   1. Trigger() : on la réveille (« mode forcé »). Elle mesure la température et
//      l'humidité, chauffe sa petite plaque à 320 degrés pendant 100 ms pour la
//      mesure de gaz, puis se rendort seule ;
//   2. Read() : un peu plus tard, on lit le résultat.
// Entre les deux, le programme est libre : rien ne reste bloqué à attendre.
//
// Comparaison C# : une classe qui enveloppe un périphérique, comme on enveloppe
// un SerialPort ; le « protocole » est la liste des registres ci-dessous.
// ============================================================================
#pragma once

#include <cstddef>
#include <cstdint>

#include "driver/i2c_master.h"   // le bus I2C d'ESP-IDF

#include "Bme680Math.h"

namespace companion::sensors {

    // Une mesure, déjà convertie en unités lisibles.
    struct Bme680Reading
    {
        float temperature = 0.0f;   // degrés Celsius
        float humidity = 0.0f;      // pour cent
        float pressurePa = 0.0f;    // pression de l'air à l'endroit du capteur, en pascals
        float gasOhms = 0.0f;       // résistance du capteur de gaz, en ohms
        bool gasValid = false;      // false : la plaque n'était pas à température, gasOhms est à ignorer
    };

    class Bme680
    {
    public:
        // Cherche la puce sur le bus (adresses 0x76 puis 0x77), la remet à zéro et lit son
        // étalonnage. Renvoie false si elle est absente ou ne répond pas comme un BME680.
        //   bus : le bus I2C déjà ouvert (celui de la carte, partagé avec le tactile).
        bool Init(i2c_master_bus_handle_t bus);

        bool IsReady() const { return device_ != nullptr; }

        // Lance une mesure. "ambientCelsius" : la température de la pièce (la dernière
        // mesurée), dont la consigne de chauffe a besoin. Le résultat est prêt
        // kMeasureMilliseconds plus tard.
        bool Trigger(int ambientCelsius);

        // Lit le résultat de la mesure lancée par Trigger(). Renvoie false s'il n'y a pas
        // de résultat nouveau (mesure pas finie) ou si la lecture a échoué.
        bool Read(Bme680Reading& reading);

        // Temps à laisser entre Trigger() et Read(), avec de la marge.
        static constexpr int kMeasureMilliseconds = 300;

        uint8_t Address() const { return address_; }
        bool IsBme688() const { return bme688_; }

    private:
        bool Open(i2c_master_bus_handle_t bus, uint8_t address);
        bool WriteRegister(uint8_t reg, uint8_t value);
        bool ReadRegisters(uint8_t reg, uint8_t* buffer, size_t length);

        i2c_master_dev_handle_t device_ = nullptr;   // « poignée » de la puce sur le bus
        uint8_t address_ = 0;
        bool bme688_ = false;
        Bme680Calibration calibration_;
    };

} // namespace companion::sensors
