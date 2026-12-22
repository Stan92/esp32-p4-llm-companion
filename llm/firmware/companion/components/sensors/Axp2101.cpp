// ============================================================================
// Axp2101.cpp — La puce d'énergie de la carte (voir Axp2101.h)
// ============================================================================
#include "Axp2101.h"

#include "esp_log.h"

namespace companion::sensors {

    namespace {

        const char* TAG = "sensors.axp2101";

        constexpr uint8_t kAddress = 0x34;

        // --- Les registres (fiche technique V1.4, chapitre 6.13) ---
        constexpr uint8_t kRegStatus = 0x00;         // deux octets d'état
        constexpr uint8_t kRegChipId = 0x03;         // identité : 0x4A
        constexpr uint8_t kRegVoltage = 0x34;        // deux octets : la tension de la batterie
        constexpr uint8_t kRegChargeCurrent = 0x62;  // bits 4-0 : le courant de charge
        constexpr uint8_t kRegChargeVoltage = 0x64;  // bits 2-0 : la tension de fin de charge
        constexpr uint8_t kRegPercent = 0xA4;        // le niveau, en pour cent

        constexpr uint8_t kChipId = 0x4A;
        constexpr int kTimeoutMs = 100;
    }

    bool Axp2101::ReadRegisters(uint8_t reg, uint8_t* buffer, size_t length)
    {
        return i2c_master_transmit_receive(device_, &reg, 1, buffer, length, kTimeoutMs) == ESP_OK;
    }

    bool Axp2101::Init(i2c_master_bus_handle_t bus)
    {
        if (device_ != nullptr)
        {
            return true;   // déjà fait
        }

        i2c_device_config_t config = {};
        config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        config.device_address = kAddress;
        config.scl_speed_hz = 100000;
        if (bus == nullptr || i2c_master_bus_add_device(bus, &config, &device_) != ESP_OK)
        {
            device_ = nullptr;
            return false;
        }

        // L'identité, trois fois de suite : sur cette carte, une adresse vide donne parfois
        // une réponse parasite (voir Bme680.cpp).
        for (int attempt = 0; attempt < 3; attempt++)
        {
            uint8_t id = 0;
            if (!ReadRegisters(kRegChipId, &id, 1) || id != kChipId)
            {
                ESP_LOGW(TAG, "Puce d'energie introuvable (identite lue : 0x%02X)", id);
                i2c_master_bus_rm_device(device_);
                device_ = nullptr;
                return false;
            }
        }

        return true;
    }

    bool Axp2101::Read(PowerStatus& status)
    {
        if (device_ == nullptr)
        {
            return false;
        }

        uint8_t state[2] = {};
        uint8_t voltage[2] = {};
        PowerRegisters registers;
        if (!ReadRegisters(kRegStatus, state, sizeof(state)) || !ReadRegisters(kRegVoltage, voltage, sizeof(voltage)) ||
            !ReadRegisters(kRegPercent, &registers.percent, 1))
        {
            return false;
        }

        registers.status1 = state[0];
        registers.status2 = state[1];
        registers.voltageHigh = voltage[0];
        registers.voltageLow = voltage[1];
        status = DecodePower(registers);
        return true;
    }

    bool Axp2101::ReadChargeSettings(int& milliamps, int& millivolts)
    {
        uint8_t current = 0;
        uint8_t voltage = 0;
        if (device_ == nullptr || !ReadRegisters(kRegChargeCurrent, &current, 1) ||
            !ReadRegisters(kRegChargeVoltage, &voltage, 1))
        {
            return false;
        }

        // Fiche technique : 25 mA par pas jusqu'à 8 (200 mA), puis 100 mA par pas jusqu'à 16.
        const int step = current & 0x1F;
        milliamps = step <= 8 ? step * 25 : (step <= 16 ? 200 + (step - 8) * 100 : -1);

        constexpr int kVoltages[8] = {5000, 4000, 4100, 4200, 4350, 4400, -1, -1};
        millivolts = kVoltages[voltage & 0x07];
        return true;
    }

} // namespace companion::sensors
