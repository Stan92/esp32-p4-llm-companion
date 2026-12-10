// ============================================================================
// HostName.h — Un nom de carte est-il acceptable ?
// ============================================================================
// Le nom de la carte sert aussi d'adresse : « bureau » donne http://bureau.local/.
// Une adresse n'accepte pas n'importe quoi. Les règles des noms de machines sur
// un réseau (les « étiquettes » du DNS) sont celles-ci :
//   - des lettres minuscules sans accent, des chiffres et le tiret, rien d'autre
//     (ni espace, ni point, ni majuscule) ;
//   - pas de tiret au début ni à la fin ;
//   - de 1 à 32 caractères (la norme en permet 63 ; 32 tiennent sur l'écran).
//
// Fonction pure, sans matériel : elle s'essaie sur PC (host_test/HostNameTest.cpp).
// ============================================================================
#pragma once

#include <cstddef>
#include <string_view>

namespace companion::web {

    inline constexpr size_t kHostNameMaxLength = 32;

    inline bool IsValidHostName(std::string_view name)
    {
        if (name.empty() || name.size() > kHostNameMaxLength || name.front() == '-' || name.back() == '-')
        {
            return false;
        }

        for (const char c : name)
        {
            const bool letter = c >= 'a' && c <= 'z';
            const bool digit = c >= '0' && c <= '9';
            if (!letter && !digit && c != '-')
            {
                return false;
            }
        }

        return true;
    }

} // namespace companion::web
