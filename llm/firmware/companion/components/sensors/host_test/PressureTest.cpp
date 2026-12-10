// ============================================================================
// PressureTest.cpp — Essai de la pression et du baromètre, sur PC
// ============================================================================
// Deux choses s'essaient sans carte, parce qu'elles ne sont que du calcul :
//   - la formule de pression de Bme680Math (CompensatePressure) et la lecture de
//     ses coefficients d'étalonnage (ParseCalibration) ;
//   - le baromètre PressureTrend : moyennes par tranche, tendance, seuils.
//
// Pour la formule, les valeurs attendues ont été calculées À PART, en double
// précision, avec la formule de la fiche technique de Bosch écrite une seconde
// fois dans un autre langage. Elles protègent contre une faute de recopie, pas
// contre une erreur de la fiche elle-même : la vérification finale se fait sur la
// carte, en comparant la pression mesurée à celle d'un service météo.
//
// Ce programme ne fait pas partie du firmware. Pour le compiler et le lancer
// (g++ sous Linux ou WSL, depuis ce dossier) :
//
//   g++ -std=c++20 -Wall -Wextra -I../include PressureTest.cpp ../Bme680Math.cpp ../PressureTrend.cpp -o pressure_test
//   ./pressure_test
//
// Il affiche une ligne par essai et rend le code 0 si tout est juste.
// ============================================================================
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "Bme680Math.h"
#include "PressureTrend.h"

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

static bool Near(float value, float expected, float tolerance)
{
    return std::fabs(value - expected) <= tolerance;
}

// Un étalonnage plausible (des valeurs de l'ordre de celles d'une vraie puce), posé octet par
// octet aux places où ParseCalibration va les chercher.
static std::array<uint8_t, kCalibrationLength> ExampleBytes()
{
    std::array<uint8_t, kCalibrationLength> b = {};
    auto word = [&b](int index, int value) {
        b[index] = static_cast<uint8_t>(value & 0xFF);
        b[index + 1] = static_cast<uint8_t>((value >> 8) & 0xFF);
    };
    word(0, 26203);                         // par_t2
    b[2] = 3;                               // par_t3
    word(4, 36477);                         // par_p1
    word(6, -10685);                        // par_p2
    b[8] = 88;                              // par_p3
    word(10, 7032);                         // par_p4
    word(12, -154);                         // par_p5
    b[14] = static_cast<uint8_t>(-8);       // par_p7 (rangé AVANT p6)
    b[15] = 30;                             // par_p6
    word(18, -992);                         // par_p8
    word(20, -3211);                        // par_p9
    b[22] = 30;                             // par_p10
    word(31, 26041);                        // par_t1
    return b;
}

static void TestCalibration()
{
    const Bme680Calibration c = ParseCalibration(ExampleBytes());
    Check(c.par_p1 == 36477 && c.par_p2 == -10685 && c.par_p3 == 88, "etalonnage : p1, p2, p3");
    Check(c.par_p4 == 7032 && c.par_p5 == -154, "etalonnage : p4, p5");
    Check(c.par_p6 == 30 && c.par_p7 == -8, "etalonnage : p6 et p7 dans le bon ordre");
    Check(c.par_p8 == -992 && c.par_p9 == -3211 && c.par_p10 == 30, "etalonnage : p8, p9, p10");
    Check(c.par_t1 == 26041 && c.par_t2 == 26203 && c.par_t3 == 3, "etalonnage : la temperature n'a pas bouge");
}

static void TestFormula()
{
    const Bme680Calibration c = ParseCalibration(ExampleBytes());

    // Trois couples (température brute, pression brute) et les résultats de référence.
    struct Case { uint32_t rawTemperature; uint32_t rawPressure; float celsius; float pascals; };
    const Case cases[] = {
        {487072, 339952, 21.998f, 101299.3f},
        {432656, 342352, 4.998f, 98000.4f},
        {528688, 340176, 35.002f, 103499.1f},
    };

    for (const Case& k : cases)
    {
        float tFine = 0.0f;
        const float celsius = CompensateTemperature(k.rawTemperature, c, tFine);
        const float pascals = CompensatePressure(k.rawPressure, tFine, c);
        char name[96];
        std::snprintf(name, sizeof(name), "formule : %.2f degres, %.1f Pa (attendu %.2f et %.1f)",
                      celsius, pascals, k.celsius, k.pascals);
        // Tolérance : les nombres à virgule sur 32 bits n'ont que 7 chiffres exacts, et
        // la formule en enchaîne une quinzaine d'opérations. 0,3 hectopascal suffit.
        Check(Near(celsius, k.celsius, 0.02f) && Near(pascals, k.pascals, 30.0f), name);
    }

    // Étalonnage vide : pas de division par zéro, la formule rend 0.
    Check(CompensatePressure(400000, 120000.0f, Bme680Calibration{}) == 0.0f, "formule : etalonnage vide");
}

// Remplit le baromètre avec une pression qui varie régulièrement : "minutes" de mesures,
// une toutes les 10 secondes, "hpaPerThreeHours" de variation, plus un bruit alterné.
static PressureTrend Fill(int minutes, float hpaPerThreeHours, float noisePascals = 0.0f)
{
    PressureTrend trend;
    const float pascalsPerSecond = hpaPerThreeHours * 100.0f / (3 * 3600);
    for (int second = 0; second <= minutes * 60; second += 10)
    {
        const float noise = ((second / 10) % 2 == 0) ? noisePascals : -noisePascals;
        trend.Add(1000 + second, 101300.0f + pascalsPerSecond * second + noise);
    }
    return trend;
}

static void TestTrend()
{
    PressureTrend empty;
    float change = 0.0f;
    Check(empty.Tendency() == PressureTendency::Unknown && empty.CurrentHpa() == 0.0f, "barometre : vide");

    Check(Fill(40, -3.0f).Tendency() == PressureTendency::Unknown, "barometre : 40 minutes ne suffisent pas");
    Check(Near(Fill(40, 0.0f).CurrentHpa(), 1013.0f, 0.01f), "barometre : pression courante");

    PressureTrend steady = Fill(200, 0.5f);
    Check(steady.Tendency() == PressureTendency::Steady, "barometre : 0,5 hPa en 3 h = stable");
    Check(steady.ChangePerThreeHours(change) && Near(change, 0.5f, 0.05f), "barometre : variation mesuree");
    Check(steady.SpanMinutes() == 180, "barometre : trois heures gardees, pas plus");

    Check(Fill(200, -2.5f).Tendency() == PressureTendency::Falling, "barometre : -2,5 hPa = baisse");
    Check(Fill(200, -5.0f).Tendency() == PressureTendency::FallingFast, "barometre : -5 hPa = baisse rapide");
    Check(Fill(200, 2.5f).Tendency() == PressureTendency::Rising, "barometre : +2,5 hPa = hausse");
    Check(Fill(200, 5.0f).Tendency() == PressureTendency::RisingFast, "barometre : +5 hPa = hausse rapide");

    // Après une heure et demie seulement, la variation est prolongée au même rythme.
    PressureTrend early = Fill(90, -2.5f);
    Check(early.ChangePerThreeHours(change) && Near(change, -2.5f, 0.1f), "barometre : 90 minutes, variation prolongee");

    // Le bruit du capteur (ici 20 pascals d'une mesure à l'autre) disparaît dans les moyennes.
    Check(Fill(200, 0.0f, 20.0f).Tendency() == PressureTendency::Steady, "barometre : le bruit ne fait pas une tendance");

    // Une valeur aberrante est ignorée.
    PressureTrend odd = Fill(200, 0.0f);
    odd.Add(1000 + 200 * 60 + 10, 0.0f);
    odd.Add(1000 + 200 * 60 + 20, 250000.0f);
    Check(Near(odd.CurrentHpa(), 1013.0f, 0.01f), "barometre : valeurs aberrantes ignorees");

    // Un silence de quatre heures : l'ancienne tendance est oubliée.
    PressureTrend gap = Fill(200, -5.0f);
    gap.Add(1000 + 200 * 60 + 4 * 3600, 100500.0f);
    gap.Add(1000 + 200 * 60 + 4 * 3600 + 400, 100500.0f);
    Check(gap.Tendency() == PressureTendency::Unknown, "barometre : oubli apres un long silence");

    Check(std::strcmp(ToCorpusWord(PressureTendency::FallingFast), "chute") == 0 &&
          std::strcmp(ToCorpusWord(PressureTendency::Steady), "stable") == 0 &&
          std::strcmp(ToCorpusWord(PressureTendency::Unknown), "") == 0, "barometre : mots du corpus");
}

// ----------------------------------------------------------------------------
// L'alerte de baisse rapide
// ----------------------------------------------------------------------------
static void TestAlert()
{
    using companion::sensors::PressureAlertPolicy;
    const int64_t hour = 3600;

    // 90 minutes à -5 hPa par trois heures : la tendance dit déjà « chute », mais la
    // pression n'a perdu que 2,5 hPa. Pas d'alerte.
    PressureTrend early = Fill(95, -5.0f);
    float change = 0.0f;
    Check(early.Tendency() == PressureTendency::FallingFast && early.ObservedChange(change) && Near(change, -2.5f, 0.15f),
          "alerte : baisse mesuree, sans prolongation");
    PressureAlertPolicy quiet;
    Check(!quiet.Update(early, 2 * hour), "alerte : pas d'alerte sur une baisse encore faible");

    // Trois heures à ce rythme : 5 hPa perdus. Une alerte, une seule, puis de nouveau
    // possible une fois l'écart minimal passé.
    PressureTrend falling = Fill(200, -5.0f);
    PressureAlertPolicy policy;
    Check(policy.Update(falling, 4 * hour), "alerte : baisse rapide mesuree");
    Check(!policy.Update(falling, 5 * hour), "alerte : pas de repetition dans les six heures");
    Check(policy.Update(falling, 11 * hour), "alerte : de nouveau possible ensuite");

    // Ni une hausse rapide, ni un baromètre sans mesures ne donnent l'alerte.
    PressureAlertPolicy other;
    Check(!other.Update(Fill(200, 5.0f), 4 * hour), "alerte : une hausse ne previent pas");
    Check(!other.Update(PressureTrend{}, 4 * hour), "alerte : rien sans mesures");
}

int main()
{
    TestCalibration();
    TestFormula();
    TestTrend();
    TestAlert();
    std::printf("%s (%d echec(s))\n", failures == 0 ? "TOUT EST JUSTE" : "DES ESSAIS ECHOUENT", failures);
    return failures == 0 ? 0 : 1;
}
