// ============================================================================
// NightRange.h — La plage de nuit
// ============================================================================
// Entre deux heures choisies, la carte se tait : pas d'alerte spontanée, pas de son à
// l'arrivée d'un message, écran éteint. Ce fichier ne contient que la question « telle
// minute de la journée est-elle dans la plage ? », sans horloge ni matériel : elle peut
// donc être essayée sur un PC (voir host_test/NightRangeTest.cpp).
//
// Les heures sont des minutes depuis minuit, de 0 (00:00) à 1439 (23:59).
//   - le début est compris dans la plage, la fin ne l'est pas : de 23:00 à 07:00, la
//     minute 07:00 est déjà le jour ;
//   - la plage peut enjamber minuit (23:00 → 07:00) ou non (01:00 → 06:00) ;
//   - début et fin égaux : plage vide, il ne fait jamais nuit.
//
// (≈ une méthode statique pure en C#, comme TimeOnly.IsBetween.)
// ============================================================================
#pragma once

namespace companion::tools
{
    constexpr int kMinutesPerDay = 24 * 60;

    constexpr bool InNightRange(int minuteOfDay, int fromMinute, int toMinute)
    {
        if (fromMinute == toMinute)
        {
            return false;
        }

        if (fromMinute < toMinute)
        {
            // La plage tient dans une même journée.
            return minuteOfDay >= fromMinute && minuteOfDay < toMinute;
        }

        // La plage enjambe minuit : le soir après le début, ou le matin avant la fin.
        return minuteOfDay >= fromMinute || minuteOfDay < toMinute;
    }
}
