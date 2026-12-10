// ============================================================================
// Bme680Math.h — Les formules du BME680 (aucun matériel ici)
// ============================================================================
// Le capteur ne donne pas des degrés ni des pourcentages : il donne des nombres
// BRUTS (la sortie de son convertisseur, « ADC »). Pour en tirer une température,
// il faut une formule, et cette formule dépend de constantes mesurées en usine
// pour CHAQUE puce : les « coefficients d'étalonnage », rangés dans sa mémoire.
//
// Ce fichier contient :
//   - la structure qui porte ces coefficients ;
//   - leur extraction depuis les octets lus dans la puce ;
//   - les formules elles-mêmes, recopiées de la fiche technique de Bosch
//     (BME680 datasheet, section 3.3 et 3.4, version « nombres à virgule »).
//
// Tout est fait de fonctions PURES : mêmes entrées, mêmes sorties, pas d'état,
// pas de matériel. Comparaison C# : une classe statique de fonctions de calcul.
// ============================================================================
#pragma once

#include <cstdint>
#include <span>

namespace companion::sensors {

    // Nombre d'octets d'étalonnage lus dans la puce (trois blocs mis bout à bout).
    inline constexpr int kCalibrationLength = 42;

    // Les coefficients d'étalonnage. Les noms (par_t1, par_h2…) sont ceux de la fiche
    // technique : « t » pour la température, « p » pour la pression, « h » pour l'humidité,
    // « g » pour le gaz.
    // Les types (signé ou non, 8 ou 16 bits) sont imposés par la fiche.
    struct Bme680Calibration
    {
        // Température
        uint16_t par_t1 = 0;
        int16_t par_t2 = 0;
        int8_t par_t3 = 0;

        // Pression
        uint16_t par_p1 = 0;
        int16_t par_p2 = 0;
        int8_t par_p3 = 0;
        int16_t par_p4 = 0;
        int16_t par_p5 = 0;
        int8_t par_p6 = 0;
        int8_t par_p7 = 0;
        int16_t par_p8 = 0;
        int16_t par_p9 = 0;
        uint8_t par_p10 = 0;

        // Humidité
        uint16_t par_h1 = 0;
        uint16_t par_h2 = 0;
        int8_t par_h3 = 0;
        int8_t par_h4 = 0;
        int8_t par_h5 = 0;
        uint8_t par_h6 = 0;
        int8_t par_h7 = 0;

        // Plaque chauffante du capteur de gaz
        int8_t par_g1 = 0;
        int16_t par_g2 = 0;
        int8_t par_g3 = 0;
        uint8_t res_heat_range = 0;
        int8_t res_heat_val = 0;
        int8_t range_sw_err = 0;
    };

    // Extrait les coefficients des 42 octets lus dans la puce :
    //   octets 0 à 22  : registres 0x8A à 0xA0 ;
    //   octets 23 à 36 : registres 0xE1 à 0xEE ;
    //   octets 37 à 41 : registres 0x00 à 0x04.
    // std::span<const uint8_t, 42> ≈ ReadOnlySpan<byte> dont la longueur est vérifiée
    // à la compilation.
    Bme680Calibration ParseCalibration(std::span<const uint8_t, kCalibrationLength> bytes);

    // Température en degrés Celsius.
    //   adc   : la valeur brute (20 bits) ;
    //   tFine : valeur intermédiaire rendue à l'appelant, dont la formule de l'humidité
    //           a besoin (l'humidité se corrige selon la température).
    float CompensateTemperature(uint32_t adc, const Bme680Calibration& calibration, float& tFine);

    // Pression de l'air en pascals (100 pascals = 1 hectopascal ; au niveau de la mer,
    // autour de 101 300). C'est la pression à l'endroit du capteur, pas celle « ramenée au
    // niveau de la mer » des bulletins météo : elle baisse d'environ 12 pascals par mètre
    // d'altitude.
    //   adc   : la valeur brute (20 bits) ;
    //   tFine : rendue par CompensateTemperature pour la MÊME mesure (la pression se
    //           corrige selon la température).
    // Rend 0 si l'étalonnage est vide (division par zéro évitée).
    float CompensatePressure(uint32_t adc, float tFine, const Bme680Calibration& calibration);

    // Humidité relative en pour cent (bornée entre 0 et 100).
    float CompensateHumidity(uint16_t adc, float tFine, const Bme680Calibration& calibration);

    // Résistance du capteur de gaz, en ohms. Plus elle est HAUTE, plus l'air est propre.
    //   adc   : la valeur brute (10 bits) ;
    //   range : la « gamme » choisie par la puce (0 à 15), comme le calibre d'un multimètre.
    // Deux puces partagent le même boîtier et le même numéro d'identité : le BME680 et le
    // BME688. Leurs formules diffèrent.
    float GasResistanceBme680(uint16_t adc, uint8_t range, const Bme680Calibration& calibration);
    float GasResistanceBme688(uint16_t adc, uint8_t range);

    // Valeur à écrire dans la puce pour que sa plaque chauffe à "targetCelsius".
    // La puce ne comprend pas les degrés : on lui donne une consigne de résistance,
    // qui dépend de la température ambiante et de l'étalonnage.
    uint8_t HeaterResistanceCode(int targetCelsius, int ambientCelsius, const Bme680Calibration& calibration);

    // Valeur à écrire dans la puce pour une durée de chauffe, en millisecondes (1 à 4032).
    // Codage : 6 bits de valeur et 2 bits de multiplicateur (x1, x4, x16, x64).
    uint8_t HeaterDurationCode(int milliseconds);

} // namespace companion::sensors
