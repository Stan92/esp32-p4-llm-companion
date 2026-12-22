// ============================================================================
// Axp2101.h — La puce d'énergie de la carte (dialogue par le bus I2C)
// ============================================================================
// L'AXP2101 fabrique toutes les tensions de la carte, charge la batterie et en mesure le
// niveau. Elle partage le bus I2C du tactile et du capteur d'ambiance, adresse 0x34.
//
// RÈGLE : ce pilote ne fait que LIRE. Un mauvais réglage de cette puce peut couper
// l'alimentation de la carte ou mal charger une batterie : il n'y a donc volontairement
// aucune fonction d'écriture ici.
//
// Comparaison C# : comme Bme680, une classe qui enveloppe un périphérique.
// ============================================================================
#pragma once

#include <cstddef>
#include <cstdint>

#include "driver/i2c_master.h"

#include "PowerStatus.h"

namespace companion::sensors {

    class Axp2101
    {
    public:
        // Cherche la puce sur le bus. false si elle ne répond pas comme un AXP2101.
        bool Init(i2c_master_bus_handle_t bus);

        bool IsReady() const { return device_ != nullptr; }

        // Lit l'état de l'alimentation. false si la lecture a échoué ("status" est inchangé).
        bool Read(PowerStatus& status);

        // Les réglages de charge en place dans la puce, pour choisir une batterie : le
        // courant (en milliampères) et la tension de fin de charge (en millivolts).
        // Une valeur inconnue vaut -1.
        bool ReadChargeSettings(int& milliamps, int& millivolts);

    private:
        bool ReadRegisters(uint8_t reg, uint8_t* buffer, size_t length);

        i2c_master_dev_handle_t device_ = nullptr;
    };

} // namespace companion::sensors
