// ============================================================================
// PowerStatus.cpp — L'alimentation de la carte (voir PowerStatus.h)
// ============================================================================
#include "PowerStatus.h"

#include <algorithm>

namespace companion::sensors {

    PowerStatus DecodePower(const PowerRegisters& registers)
    {
        // « >> n » décale les bits vers la droite, « & masque » ne garde que ceux que l'on
        // veut (les mêmes opérateurs qu'en C#).
        PowerStatus status;
        status.usb = ((registers.status1 >> 5) & 1) != 0;
        status.battery = ((registers.status1 >> 3) & 1) != 0;
        if (!status.battery)
        {
            return status;   // niveau, tension et charge n'ont pas de sens sans batterie
        }

        const int current = (registers.status2 >> 5) & 0b11;   // 0 = repos, 1 = charge, 2 = décharge
        const int stage = registers.status2 & 0b111;           // 4 = charge terminée
        status.charging = current == 1;
        status.full = status.usb && !status.charging && stage == 4;
        status.percent = std::min<int>(registers.percent, 100);
        status.millivolts = ((registers.voltageHigh & 0x3F) << 8) | registers.voltageLow;
        return status;
    }

    std::string PowerText(const PowerStatus& status)
    {
        if (!status.battery)
        {
            return "Aucune";
        }

        if (status.full)
        {
            return "Charg\xC3\xA9" "e";
        }

        // Espace insécable (U+00A0) entre le nombre et le signe, comme ailleurs à l'écran.
        const std::string level = std::to_string(status.percent) + "\xC2\xA0%";
        return status.charging ? level + ", en charge" : level;
    }

    std::vector<PowerEvent> PowerWatch::Update(const PowerStatus& status)
    {
        std::vector<PowerEvent> events;
        if (!status.battery)
        {
            known_ = false;
            return events;
        }

        if (!known_ || status.usb != previous_.usb)
        {
            events.push_back(status.usb ? PowerEvent::UsbOn : PowerEvent::UsbOff);
        }

        if (known_ && status.charging && !previous_.charging)
        {
            events.push_back(PowerEvent::ChargeOn);
        }

        if (known_ && status.full && !previous_.full)
        {
            events.push_back(PowerEvent::ChargeDone);
        }

        known_ = true;
        previous_ = status;
        return events;
    }

} // namespace companion::sensors
