// ============================================================================
// Bme680.cpp — Le pilote du capteur BME680
// ============================================================================
#include "Bme680.h"

#include <array>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"   // vTaskDelay

namespace companion::sensors {

    namespace {

        const char* TAG = "sensors.bme680";

        // --- Les registres (numéros donnés par la fiche technique, section 5) ---
        constexpr uint8_t kRegChipId = 0xD0;        // identité : toujours 0x61
        constexpr uint8_t kRegVariant = 0xF0;       // 0 = BME680, 1 = BME688
        constexpr uint8_t kRegReset = 0xE0;         // y écrire 0xB6 remet la puce à zéro
        constexpr uint8_t kRegCalibration1 = 0x8A;  // étalonnage, premier bloc (23 octets)
        constexpr uint8_t kRegCalibration2 = 0xE1;  // étalonnage, deuxième bloc (14 octets)
        constexpr uint8_t kRegCalibration3 = 0x00;  // étalonnage, troisième bloc (5 octets)
        constexpr uint8_t kRegCtrlGas0 = 0x70;      // bit 3 à 1 : plaque chauffante coupée
        constexpr uint8_t kRegCtrlGas1 = 0x71;      // mise en route de la mesure de gaz
        constexpr uint8_t kRegCtrlHum = 0x72;       // précision de la mesure d'humidité
        constexpr uint8_t kRegCtrlMeas = 0x74;      // précision de la température + ordre de mesure
        constexpr uint8_t kRegConfig = 0x75;        // filtre de lissage (inutilisé ici)
        constexpr uint8_t kRegHeaterResistance = 0x5A;   // consigne de chauffe
        constexpr uint8_t kRegHeaterDuration = 0x64;     // durée de chauffe
        constexpr uint8_t kRegField = 0x1D;         // début du bloc de résultats (17 octets)

        constexpr uint8_t kChipId = 0x61;
        constexpr uint8_t kResetCommand = 0xB6;

        // --- Les réglages retenus ---
        // « Suréchantillonnage » : la puce fait plusieurs mesures et en rend la moyenne.
        // Température x2 (code 2), humidité x1 (code 1), pression x4 (code 3) : la pression
        // sert à suivre une tendance de quelques dixièmes d'hectopascal, d'où la moyenne sur
        // quatre mesures. Le code 0 voudrait dire « ne pas mesurer ».
        constexpr uint8_t kHumidityOversampling = 0x01;
        constexpr uint8_t kTemperatureOversampling = 0x02;
        constexpr uint8_t kPressureOversampling = 0x03;
        constexpr uint8_t kForcedMode = 0x01;       // « fais UNE mesure, puis rendors-toi »

        // Chauffe pour la mesure de gaz : les valeurs d'exemple de Bosch.
        constexpr int kHeaterCelsius = 320;
        constexpr int kHeaterMilliseconds = 100;

        // Délai maximal d'un échange sur le bus, en millisecondes.
        constexpr int kTimeoutMs = 100;

    } // namespace

    bool Bme680::WriteRegister(uint8_t reg, uint8_t value)
    {
        // Écrire = envoyer deux octets : le numéro du registre, puis la valeur.
        const uint8_t message[2] = {reg, value};
        return i2c_master_transmit(device_, message, sizeof(message), kTimeoutMs) == ESP_OK;
    }

    bool Bme680::ReadRegisters(uint8_t reg, uint8_t* buffer, size_t length)
    {
        // Lire = envoyer le numéro du premier registre, puis recevoir "length" octets :
        // la puce avance toute seule d'un registre à chaque octet lu.
        return i2c_master_transmit_receive(device_, &reg, 1, buffer, length, kTimeoutMs) == ESP_OK;
    }

    bool Bme680::Open(i2c_master_bus_handle_t bus, uint8_t address)
    {
        // « Ouvrir » la puce : dire au pilote I2C son adresse et la vitesse (100 kHz).
        i2c_device_config_t config = {};
        config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        config.device_address = address;
        config.scl_speed_hz = 100000;

        if (i2c_master_bus_add_device(bus, &config, &device_) != ESP_OK)
        {
            device_ = nullptr;
            return false;
        }

        // Sur cette carte, une adresse vide donne parfois une réponse parasite. On exige
        // donc l'identité 0x61 trois fois de suite avant de croire à la présence de la puce.
        for (int attempt = 0; attempt < 3; attempt++)
        {
            uint8_t id = 0;
            if (!ReadRegisters(kRegChipId, &id, 1) || id != kChipId)
            {
                i2c_master_bus_rm_device(device_);
                device_ = nullptr;
                return false;
            }
        }

        address_ = address;
        return true;
    }

    bool Bme680::Init(i2c_master_bus_handle_t bus)
    {
        if (device_ != nullptr)
        {
            return true;   // déjà fait
        }

        if (bus == nullptr || (!Open(bus, 0x76) && !Open(bus, 0x77)))
        {
            ESP_LOGW(TAG, "Capteur BME680 introuvable (adresses 0x76 et 0x77)");
            return false;
        }

        // Remise à zéro : la puce repart de ses réglages d'usine. Elle demande quelques
        // millisecondes avant d'accepter la suite.
        WriteRegister(kRegReset, kResetCommand);
        vTaskDelay(pdMS_TO_TICKS(10));

        // BME680 ou BME688 ? Même identité, mais la mesure de gaz se lit ailleurs.
        uint8_t variant = 0;
        ReadRegisters(kRegVariant, &variant, 1);
        bme688_ = variant == 0x01;

        // L'étalonnage : trois blocs de registres, mis bout à bout dans un seul tableau.
        // std::array<uint8_t, 42> ≈ byte[42], de taille fixe et connue du compilateur.
        std::array<uint8_t, kCalibrationLength> bytes = {};
        const bool read = ReadRegisters(kRegCalibration1, bytes.data(), 23) &&
                          ReadRegisters(kRegCalibration2, bytes.data() + 23, 14) &&
                          ReadRegisters(kRegCalibration3, bytes.data() + 37, 5);
        if (!read)
        {
            ESP_LOGW(TAG, "Lecture de l'etalonnage impossible");
            i2c_master_bus_rm_device(device_);
            device_ = nullptr;
            return false;
        }

        calibration_ = ParseCalibration(bytes);
        ESP_LOGI(TAG, "%s trouve a l'adresse 0x%02X", bme688_ ? "BME688" : "BME680", address_);
        return true;
    }

    bool Bme680::Trigger(int ambientCelsius)
    {
        if (device_ == nullptr)
        {
            return false;
        }

        // La mesure de gaz s'active par un bit dont la place diffère selon la puce :
        // bit 4 (0x10) pour le BME680, bit 5 (0x20) pour le BME688.
        const uint8_t runGas = bme688_ ? 0x20 : 0x10;

        // Le registre se découpe en trois : « << 5 » place le code de la température dans
        // les 3 bits de gauche, « << 2 » celui de la pression dans les 3 suivants, et les
        // 2 bits de droite portent l'ordre de mesure. L'écrire en dernier : c'est lui qui
        // réveille la puce.
        const uint8_t measure = static_cast<uint8_t>(
            (kTemperatureOversampling << 5) | (kPressureOversampling << 2) | kForcedMode);

        return WriteRegister(kRegCtrlHum, kHumidityOversampling) &&
               WriteRegister(kRegConfig, 0x00) &&
               WriteRegister(kRegHeaterResistance, HeaterResistanceCode(kHeaterCelsius, ambientCelsius, calibration_)) &&
               WriteRegister(kRegHeaterDuration, HeaterDurationCode(kHeaterMilliseconds)) &&
               WriteRegister(kRegCtrlGas0, 0x00) &&      // plaque chauffante autorisée
               WriteRegister(kRegCtrlGas1, runGas) &&    // mesure de gaz, réglage de chauffe n° 0
               WriteRegister(kRegCtrlMeas, measure);
    }

    bool Bme680::Read(Bme680Reading& reading)
    {
        if (device_ == nullptr)
        {
            return false;
        }

        // Le bloc de résultats : 17 registres lus d'un coup, pour que toutes les valeurs
        // viennent de la MÊME mesure.
        uint8_t f[17] = {};
        if (!ReadRegisters(kRegField, f, sizeof(f)))
        {
            return false;
        }

        // Bit 7 du premier octet : « une mesure nouvelle est disponible ».
        if ((f[0] & 0x80) == 0)
        {
            return false;
        }

        // Les valeurs brutes sont découpées sur plusieurs octets ; on les rassemble.
        // Pression : 20 bits (octets 2, 3 et les 4 bits de gauche du 4).
        const uint32_t rawPressure = (static_cast<uint32_t>(f[2]) << 12) | (static_cast<uint32_t>(f[3]) << 4) | (f[4] >> 4);
        // Température : 20 bits (octets 5, 6 et les 4 bits de gauche du 7).
        const uint32_t rawTemperature = (static_cast<uint32_t>(f[5]) << 12) | (static_cast<uint32_t>(f[6]) << 4) | (f[7] >> 4);
        // Humidité : 16 bits (octets 8 et 9).
        const uint16_t rawHumidity = static_cast<uint16_t>((static_cast<uint16_t>(f[8]) << 8) | f[9]);

        // Gaz : 10 bits + la gamme + deux drapeaux, à un endroit qui dépend de la puce.
        const int gas = bme688_ ? 15 : 13;
        const uint16_t rawGas = static_cast<uint16_t>((static_cast<uint16_t>(f[gas]) << 2) | (f[gas + 1] >> 6));
        const uint8_t gasRange = f[gas + 1] & 0x0F;
        // Bit 5 : la mesure de gaz a bien eu lieu ; bit 4 : la plaque a atteint sa température.
        const bool gasValid = (f[gas + 1] & 0x20) != 0 && (f[gas + 1] & 0x10) != 0;

        float tFine = 0.0f;
        reading.temperature = CompensateTemperature(rawTemperature, calibration_, tFine);
        reading.pressurePa = CompensatePressure(rawPressure, tFine, calibration_);
        reading.humidity = CompensateHumidity(rawHumidity, tFine, calibration_);
        reading.gasOhms = bme688_ ? GasResistanceBme688(rawGas, gasRange)
                                  : GasResistanceBme680(rawGas, gasRange, calibration_);
        reading.gasValid = gasValid;
        return true;
    }

} // namespace companion::sensors
