// ============================================================================
// Bme680Math.cpp — Les formules du BME680
// ============================================================================
// Les formules viennent de la fiche technique de Bosch et de son pilote de
// référence (BME68x Sensor API, version « virgule flottante »). Les constantes
// (16384, 131072…) sont des puissances de deux choisies par Bosch : inutile de
// leur chercher un sens physique.
// ============================================================================
#include "Bme680Math.h"

#include <algorithm>   // std::clamp

namespace companion::sensors {

    namespace {

        // Assemble deux octets en un nombre de 16 bits : "low" porte les 8 bits de droite.
        // « << 8 » décale de 8 bits vers la gauche (multiplie par 256) ; « | » réunit les bits.
        // Comparaison C# : BitConverter.ToUInt16, ou BinaryPrimitives.ReadUInt16LittleEndian.
        constexpr uint16_t Word(uint8_t low, uint8_t high)
        {
            return static_cast<uint16_t>((static_cast<uint16_t>(high) << 8) | low);
        }

    } // namespace

    Bme680Calibration ParseCalibration(std::span<const uint8_t, kCalibrationLength> b)
    {
        Bme680Calibration c;

        // static_cast<int8_t> : relit le même octet comme un nombre SIGNÉ (-128 à 127).
        c.par_t2 = static_cast<int16_t>(Word(b[0], b[1]));
        c.par_t3 = static_cast<int8_t>(b[2]);
        c.par_t1 = Word(b[31], b[32]);

        // Pression : dans le premier bloc, entre les coefficients de température. Attention
        // à l'ordre : p7 est rangé AVANT p6, et les octets 9, 16 et 17 ne servent pas.
        c.par_p1 = Word(b[4], b[5]);
        c.par_p2 = static_cast<int16_t>(Word(b[6], b[7]));
        c.par_p3 = static_cast<int8_t>(b[8]);
        c.par_p4 = static_cast<int16_t>(Word(b[10], b[11]));
        c.par_p5 = static_cast<int16_t>(Word(b[12], b[13]));
        c.par_p7 = static_cast<int8_t>(b[14]);
        c.par_p6 = static_cast<int8_t>(b[15]);
        c.par_p8 = static_cast<int16_t>(Word(b[18], b[19]));
        c.par_p9 = static_cast<int16_t>(Word(b[20], b[21]));
        c.par_p10 = b[22];

        // par_h1 et par_h2 font 12 bits chacun et se PARTAGENT l'octet 24 :
        // ses 4 bits de droite vont à h1, ses 4 bits de gauche à h2.
        c.par_h1 = static_cast<uint16_t>((static_cast<uint16_t>(b[25]) << 4) | (b[24] & 0x0F));
        c.par_h2 = static_cast<uint16_t>((static_cast<uint16_t>(b[23]) << 4) | (b[24] >> 4));
        c.par_h3 = static_cast<int8_t>(b[26]);
        c.par_h4 = static_cast<int8_t>(b[27]);
        c.par_h5 = static_cast<int8_t>(b[28]);
        c.par_h6 = b[29];
        c.par_h7 = static_cast<int8_t>(b[30]);

        c.par_g2 = static_cast<int16_t>(Word(b[33], b[34]));
        c.par_g1 = static_cast<int8_t>(b[35]);
        c.par_g3 = static_cast<int8_t>(b[36]);

        // Trois réglages rangés à part (registres 0x00, 0x02 et 0x04).
        c.res_heat_val = static_cast<int8_t>(b[37]);
        c.res_heat_range = static_cast<uint8_t>((b[39] & 0x30) >> 4);      // bits 4 et 5
        c.range_sw_err = static_cast<int8_t>(static_cast<int8_t>(b[41] & 0xF0) / 16);   // 4 bits de gauche, signés

        return c;
    }

    float CompensateTemperature(uint32_t adc, const Bme680Calibration& c, float& tFine)
    {
        const float raw = static_cast<float>(adc);
        const float var1 = ((raw / 16384.0f) - (c.par_t1 / 1024.0f)) * c.par_t2;
        const float delta = (raw / 131072.0f) - (c.par_t1 / 8192.0f);
        const float var2 = delta * delta * (c.par_t3 * 16.0f);

        tFine = var1 + var2;
        return tFine / 5120.0f;
    }

    float CompensatePressure(uint32_t adc, float tFine, const Bme680Calibration& c)
    {
        // La formule de Bosch, étape par étape. Elle n'a pas de sens physique lisible :
        // c'est un polynôme ajusté en usine, dont les coefficients corrigent à la fois la
        // non-linéarité du capteur et l'effet de la température.
        float var1 = (tFine / 2.0f) - 64000.0f;
        float var2 = var1 * var1 * (c.par_p6 / 131072.0f);
        var2 = var2 + (var1 * c.par_p5 * 2.0f);
        var2 = (var2 / 4.0f) + (c.par_p4 * 65536.0f);
        var1 = (((c.par_p3 * var1 * var1) / 16384.0f) + (c.par_p2 * var1)) / 524288.0f;
        var1 = (1.0f + (var1 / 32768.0f)) * c.par_p1;

        // Étalonnage vide (par_p1 nul) : on diviserait par zéro.
        if (static_cast<int>(var1) == 0)
        {
            return 0.0f;
        }

        float pressure = 1048576.0f - static_cast<float>(adc);
        pressure = ((pressure - (var2 / 4096.0f)) * 6250.0f) / var1;
        var1 = (c.par_p9 * pressure * pressure) / 2147483648.0f;
        var2 = pressure * (c.par_p8 / 32768.0f);
        const float scaled = pressure / 256.0f;
        const float var3 = scaled * scaled * scaled * (c.par_p10 / 131072.0f);
        return pressure + (var1 + var2 + var3 + (c.par_p7 * 128.0f)) / 16.0f;
    }

    float CompensateHumidity(uint16_t adc, float tFine, const Bme680Calibration& c)
    {
        const float temperature = tFine / 5120.0f;

        const float var1 = static_cast<float>(adc) - ((c.par_h1 * 16.0f) + ((c.par_h3 / 2.0f) * temperature));
        const float var2 = var1 * ((c.par_h2 / 262144.0f) *
                                   (1.0f + ((c.par_h4 / 16384.0f) * temperature) +
                                    ((c.par_h5 / 1048576.0f) * temperature * temperature)));
        const float var3 = c.par_h6 / 16384.0f;
        const float var4 = c.par_h7 / 2097152.0f;
        const float humidity = var2 + ((var3 + (var4 * temperature)) * var2 * var2);

        return std::clamp(humidity, 0.0f, 100.0f);
    }

    float GasResistanceBme680(uint16_t adc, uint8_t range, const Bme680Calibration& c)
    {
        // Petites corrections propres à chaque gamme, en pour cent (tables de Bosch).
        static constexpr float kCorrection1[16] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, -1.0f, 0.0f, -0.8f,
                                                   0.0f, 0.0f, -0.2f, -0.5f, 0.0f, -1.0f, 0.0f, 0.0f};
        static constexpr float kCorrection2[16] = {0.0f, 0.0f, 0.0f, 0.0f, 0.1f, 0.7f, 0.0f, -0.8f,
                                                   -0.1f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};

        range &= 0x0F;   // garde les 4 bits de droite : un indice entre 0 et 15, jamais hors table
        const float rangeFactor = static_cast<float>(1u << range);   // 2 puissance "range"

        const float var1 = 1340.0f + (5.0f * c.range_sw_err);
        const float var2 = var1 * (1.0f + (kCorrection1[range] / 100.0f));
        const float var3 = 1.0f + (kCorrection2[range] / 100.0f);

        return 1.0f / (var3 * 0.000000125f * rangeFactor * (((static_cast<float>(adc) - 512.0f) / var2) + 1.0f));
    }

    float GasResistanceBme688(uint16_t adc, uint8_t range)
    {
        range &= 0x0F;
        const uint32_t var1 = 262144u >> range;
        const int32_t var2 = 4096 + ((static_cast<int32_t>(adc) - 512) * 3);

        return 1000000.0f * static_cast<float>(var1) / static_cast<float>(var2);
    }

    uint8_t HeaterResistanceCode(int targetCelsius, int ambientCelsius, const Bme680Calibration& c)
    {
        // La plaque ne doit pas dépasser 400 degrés.
        const float target = static_cast<float>(std::min(targetCelsius, 400));

        const float var1 = (c.par_g1 / 16.0f) + 49.0f;
        const float var2 = ((c.par_g2 / 32768.0f) * 0.0005f) + 0.00235f;
        const float var3 = c.par_g3 / 1024.0f;
        const float var4 = var1 * (1.0f + (var2 * target));
        const float var5 = var4 + (var3 * static_cast<float>(ambientCelsius));

        const float code = 3.4f * ((var5 * (4.0f / (4.0f + c.res_heat_range)) *
                                    (1.0f / (1.0f + (c.res_heat_val * 0.002f)))) - 25.0f);

        return static_cast<uint8_t>(std::clamp(code, 0.0f, 255.0f));
    }

    uint8_t HeaterDurationCode(int milliseconds)
    {
        if (milliseconds >= 4032)
        {
            return 0xFF;   // le maximum que la puce sait coder
        }

        // On divise par 4 tant que la valeur ne tient pas sur 6 bits (0 à 63), en comptant
        // les divisions : ce compte est le multiplicateur (0 → x1, 1 → x4, 2 → x16, 3 → x64).
        int value = std::max(milliseconds, 1);
        int factor = 0;
        while (value > 0x3F)
        {
            value /= 4;
            factor++;
        }

        // Le multiplicateur occupe les 2 bits de gauche : « * 64 » le décale de 6 bits.
        return static_cast<uint8_t>(value + (factor * 64));
    }

} // namespace companion::sensors
