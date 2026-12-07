// ============================================================================
// WifiQrParser.h — Lit le texte d'un code QR de partage Wi-Fi
// ============================================================================
// Un téléphone qui partage son réseau affiche un code QR contenant un texte de
// la forme :   WIFI:T:WPA;S:NomDuReseau;P:MotDePasse;;
//   T = type de sécurité, S = nom du réseau, P = mot de passe, H = réseau caché.
// Les champs viennent dans un ordre quelconque ; les caractères spéciaux d'une
// valeur ( ; , : \ " ) sont précédés d'une barre oblique inverse.
//
// TRADUCTION de la classe C# de référence : pc\LlmLab.Agent\WifiQrParser.cs.
// Toute modification se fait des deux côtés (les tests sont côté C#).
//
// Règle de sécurité : aucun message d'erreur ne contient le mot de passe.
// ============================================================================
#pragma once

#include <string>
#include <string_view>

namespace companion::wifi {

    // Ce qu'un code QR de partage contient d'utile.
    struct WifiCredentials
    {
        std::string ssid;       // le nom du réseau
        std::string password;   // vide pour un réseau ouvert. NE JAMAIS L'ÉCRIRE DANS UN LOG.
        bool open = false;      // true : réseau sans mot de passe
        bool hidden = false;    // true : le réseau ne diffuse pas son nom
    };

    class WifiQrParser
    {
    public:
        static constexpr std::string_view kPrefix = "WIFI:";
        static constexpr size_t kMaxSsidBytes = 32;       // norme Wi-Fi, en octets UTF-8
        static constexpr size_t kMinPasswordBytes = 8;    // minimum d'un mot de passe WPA
        static constexpr size_t kMaxPasswordBytes = 64;   // 63 caractères, ou 64 chiffres hexadécimaux

        // Le texte est-il un partage Wi-Fi ? (sans l'analyser)
        static bool IsWifiQr(std::string_view text);

        // Extrait le réseau et le mot de passe. Renvoie false et remplit "problem"
        // (sans le mot de passe) si le texte ne décrit pas un réseau utilisable.
        // ≈ bool TryParse(string, out WifiCredentials, out string) en C#.
        static bool TryParse(std::string_view text, WifiCredentials& credentials, std::string& problem);
    };

} // namespace companion::wifi
