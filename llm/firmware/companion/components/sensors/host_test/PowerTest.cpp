// ============================================================================
// PowerTest.cpp — Essai sur PC de l'état de l'alimentation (PowerStatus)
// ============================================================================
// Aucun matériel : on donne les octets que la puce AXP2101 rendrait (d'après sa fiche
// technique), et l'on vérifie ce que le programme en comprend.
//
// Compilation et lancement (g++ sous Linux ou WSL, depuis ce dossier) :
//
//   g++ -std=c++20 -Wall -Wextra -I../include PowerTest.cpp ../PowerStatus.cpp -o power_test
//   ./power_test
//
// Le programme affiche une ligne par vérification et se termine par le code 0
// si tout est juste, 1 sinon.
// ============================================================================
#include <cstdio>
#include <vector>

#include "PowerStatus.h"

using namespace companion::sensors;

static int failures = 0;

static void Check(bool ok, const char* name)
{
    std::printf("%s  %s\n", ok ? "ok    " : "ECHEC ", name);
    if (!ok)
    {
        ++failures;
    }
}

int main()
{
    // 3 954 mV = 0x0F72. Les deux bits du haut du registre 0x34 ne font pas partie de la tension.
    const PowerRegisters usbOnly{0b0010'0000, 0b0000'0101, 0xCF, 0x72, 55};
    const PowerRegisters charging{0b0010'1000, 0b0011'0010, 0xCF, 0x72, 55};
    const PowerRegisters full{0b0010'1000, 0b0001'0100, 0x10, 0x68, 100};
    const PowerRegisters onBattery{0b0000'1000, 0b0101'0101, 0x0F, 0x72, 54};

    PowerStatus status = DecodePower(usbOnly);
    Check(status.usb && !status.battery, "USB sans batterie");
    Check(status.percent == 0 && status.millivolts == 0 && !status.charging, "sans batterie, ni niveau ni tension ni charge");
    Check(PowerText(status) == "Aucune", "texte sans batterie");

    status = DecodePower(charging);
    Check(status.usb && status.battery && status.charging && !status.full, "en charge");
    Check(status.percent == 55 && status.millivolts == 3954, "niveau et tension");
    Check(PowerText(status) == "55\xC2\xA0%, en charge", "texte en charge");

    status = DecodePower(full);
    Check(status.full && !status.charging && status.millivolts == 4200, "charge terminee");
    Check(PowerText(status) == "Charg\xC3\xA9" "e", "texte charge terminee");

    status = DecodePower(onBattery);
    Check(!status.usb && status.battery && !status.charging && !status.full, "sur batterie");
    Check(PowerText(status) == "54\xC2\xA0%", "texte sur batterie");

    // « Charge terminée » lu alors que l'USB est parti : ce n'est plus vrai.
    Check(!DecodePower({0b0000'1000, 0b0101'0100, 0x10, 0x68, 100}).full, "pas de charge terminee sans USB");
    Check(DecodePower({0b0010'1000, 0, 0, 0, 255}).percent == 100, "niveau borne a 100");

    using Events = std::vector<PowerEvent>;
    PowerWatch watch;
    Check(watch.Update(DecodePower(usbOnly)).empty(), "sans batterie, aucun evenement");
    Check(watch.Update(DecodePower(charging)) == Events{PowerEvent::UsbOn}, "premiere lecture avec batterie : USB");
    Check(watch.Update(DecodePower(charging)).empty(), "rien de nouveau, rien a dire");
    Check(watch.Update(DecodePower(full)) == Events{PowerEvent::ChargeDone}, "charge terminee signalee");
    Check(watch.Update(DecodePower(onBattery)) == Events{PowerEvent::UsbOff}, "cable debranche");
    Check(watch.Update(DecodePower(charging)) == Events{PowerEvent::UsbOn, PowerEvent::ChargeOn}, "cable rebranche, la charge reprend");
    Check(watch.Update(DecodePower(usbOnly)).empty(), "batterie retiree : aucun evenement");
    Check(watch.Update(DecodePower(onBattery)) == Events{PowerEvent::UsbOff}, "nouveau point de depart apres un retrait");

    std::printf("%s (%d echec(s))\n", failures == 0 ? "TOUT EST JUSTE" : "DES ESSAIS ECHOUENT", failures);
    return failures == 0 ? 0 : 1;
}
