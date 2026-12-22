// ============================================================================
// PowerStatus.h — L'alimentation de la carte : câble USB, batterie, charge
// ============================================================================
// La puce d'énergie AXP2101 sait d'où vient le courant et où en est la batterie. Elle
// range ces réponses dans des octets dont chaque BIT a un sens. Ce fichier contient ce
// qui n'a besoin d'aucun matériel, et qui s'essaie donc sur PC (host_test/PowerTest.cpp) :
//   - DecodePower : des octets lus dans la puce à une structure lisible ;
//   - PowerText   : le texte montré dans les Réglages ;
//   - PowerWatch  : ce qui vient de changer, à signaler à Kiwibi.
//
// Comparaison C# : un record, une classe statique de fonctions pures, et une petite
// classe qui se souvient de l'état précédent.
// ============================================================================
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace companion::sensors {

    struct PowerStatus
    {
        bool usb = false;       // du courant arrive par une prise USB (ordinateur, chargeur ou batterie externe)
        bool battery = false;   // une batterie est branchée sur la prise BAT de la carte
        bool charging = false;  // elle est en train de se charger
        bool full = false;      // sa charge est terminée
        int percent = 0;        // son niveau, de 0 à 100, calculé par la puce ; 0 sans batterie
        int millivolts = 0;     // sa tension ; 0 sans batterie
    };

    // Les octets lus dans la puce, avec le numéro de leur registre dans la fiche technique
    // (AXP2101 Datasheet V1.4, chapitre 6.13).
    struct PowerRegisters
    {
        uint8_t status1 = 0;      // 0x00 : bit 5 = USB présent, bit 3 = batterie présente
        uint8_t status2 = 0;      // 0x01 : bits 6-5 = sens du courant, bits 2-0 = étape de la charge
        uint8_t voltageHigh = 0;  // 0x34 : bits 5-0 = le haut de la tension, en millivolts
        uint8_t voltageLow = 0;   // 0x35 : le bas de la tension
        uint8_t percent = 0;      // 0xA4 : le niveau, en pour cent
    };

    PowerStatus DecodePower(const PowerRegisters& registers);

    // « 82 % », « 82 %, en charge », « Chargée », ou « Aucune » sans batterie.
    std::string PowerText(const PowerStatus& status);

    enum class PowerEvent
    {
        UsbOn,        // le courant arrive de nouveau par l'USB
        UsbOff,       // la carte passe sur sa batterie
        ChargeOn,     // la batterie commence à se charger
        ChargeDone,   // sa charge est terminée
    };

    // Compare chaque lecture à la précédente. Sans batterie, rien n'est signalé : la carte
    // est forcément sur l'USB, puisqu'elle fonctionne.
    class PowerWatch
    {
    public:
        // Les événements de cette lecture, souvent aucun. À la première lecture avec une
        // batterie, dit toujours d'où vient le courant : c'est un point de départ.
        std::vector<PowerEvent> Update(const PowerStatus& status);

    private:
        bool known_ = false;       // une lecture précédente existe, avec une batterie
        PowerStatus previous_;
    };

} // namespace companion::sensors
