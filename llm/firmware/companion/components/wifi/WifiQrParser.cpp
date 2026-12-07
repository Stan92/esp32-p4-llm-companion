// ============================================================================
// WifiQrParser.cpp — Traduction de pc\LlmLab.Agent\WifiQrParser.cs
// ============================================================================
// Différence avec le C# à garder en tête : une std::string contient des OCTETS
// (ici de l'UTF-8), pas des caractères. size() donne donc directement la longueur
// en octets, celle que la norme Wi-Fi limite. En C#, il fallait
// Encoding.UTF8.GetByteCount.
// ============================================================================
#include "WifiQrParser.h"

#include <cctype>   // std::toupper

namespace companion::wifi {

    namespace {

        // Copie en majuscules (lettres simples seulement : les types de sécurité n'ont pas d'accents).
        std::string ToUpper(std::string_view text)
        {
            std::string result(text);
            for (char& c : result)
            {
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            }

            return result;
        }

    } // namespace

    bool WifiQrParser::IsWifiQr(std::string_view text)
    {
        return text.substr(0, kPrefix.size()) == kPrefix;
    }

    bool WifiQrParser::TryParse(std::string_view text, WifiCredentials& credentials, std::string& problem)
    {
        credentials = WifiCredentials{};

        if (!IsWifiQr(text))
        {
            problem = "le texte ne commence pas par WIFI:";
            return false;
        }

        // Les valeurs trouvées, et pour chacune un drapeau « champ présent »
        // (le C# utilisait des string? valant null ; ici une valeur et un booléen).
        std::string type, ssid, password, hidden;
        bool hasType = false, hasSsid = false, hasPassword = false, hasHidden = false;

        // Parcours caractère par caractère : un « ; » précédé d'une barre oblique
        // inverse fait partie de la valeur, on ne peut donc pas simplement découper.
        size_t position = kPrefix.size();
        while (position < text.size())
        {
            // Champ vide (le « ;; » final) : on passe.
            if (text[position] == ';')
            {
                position++;
                continue;
            }

            // Le nom du champ : tout ce qui précède le premier « : ».
            const size_t colon = text.find(':', position);
            if (colon == std::string_view::npos)
            {
                problem = "champ sans deux-points";
                return false;
            }

            const std::string_view key = text.substr(position, colon - position);
            position = colon + 1;

            // La valeur : jusqu'au prochain « ; » non précédé d'une barre oblique inverse.
            // (Un dernier champ sans « ; » final est toléré.)
            std::string value;
            while (position < text.size())
            {
                const char c = text[position++];
                if (c == '\\')
                {
                    if (position >= text.size())
                    {
                        problem = "barre oblique inverse en fin de texte";
                        return false;
                    }

                    value += text[position++];
                }
                else if (c == ';')
                {
                    break;
                }
                else
                {
                    value += c;
                }
            }

            // Un même champ deux fois : code douteux, on refuse plutôt que de choisir.
            if (key == "T")
            {
                if (hasType) { problem = "champ T en double"; return false; }
                type = value;
                hasType = true;
            }
            else if (key == "S")
            {
                if (hasSsid) { problem = "champ S en double"; return false; }
                ssid = value;
                hasSsid = true;
            }
            else if (key == "P")
            {
                if (hasPassword) { problem = "champ P en double"; return false; }
                password = value;
                hasPassword = true;
            }
            else if (key == "H")
            {
                if (hasHidden) { problem = "champ H en double"; return false; }
                hidden = value;
                hasHidden = true;
            }
            // Autres champs (réseaux d'entreprise) : ignorés.
        }

        // --- Le nom du réseau ---
        if (ssid.empty())
        {
            problem = "nom de reseau absent";
            return false;
        }

        if (ssid.size() > kMaxSsidBytes)
        {
            problem = "nom de reseau trop long";
            return false;
        }

        // --- Le type de sécurité ---
        const std::string kind = ToUpper(type);
        bool open = false;
        if (kind.empty() || kind == "NOPASS")
        {
            open = true;
        }
        else if (kind == "WEP")
        {
            problem = "securite WEP non acceptee";
            return false;
        }
        else if (kind == "WPA2-EAP")
        {
            problem = "reseau d'entreprise non accepte";
            return false;
        }
        else if (kind != "WPA" && kind != "WPA2" && kind != "WPA3" && kind != "SAE" && kind != "WPA/WPA2")
        {
            problem = "type de securite inconnu";
            return false;
        }

        // --- Le mot de passe ---
        if (open)
        {
            password.clear();   // un réseau ouvert n'en porte pas
        }
        else if (password.size() < kMinPasswordBytes)
        {
            problem = "mot de passe trop court";
            return false;
        }
        else if (password.size() > kMaxPasswordBytes)
        {
            problem = "mot de passe trop long";
            return false;
        }

        credentials.ssid = ssid;
        credentials.password = password;
        credentials.open = open;
        credentials.hidden = ToUpper(hidden) == "TRUE";
        problem.clear();
        return true;
    }

} // namespace companion::wifi
