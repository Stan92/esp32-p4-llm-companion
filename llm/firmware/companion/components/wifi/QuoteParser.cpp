// ============================================================================
// QuoteParser.cpp — Lire les citations dans la réponse du service
// ============================================================================
#include "QuoteParser.h"

#include <algorithm>
#include <cstdint>

namespace companion::wifi {

    namespace {

        // La valeur d'un chiffre hexadécimal, ou -1.
        int HexValue(char c)
        {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return -1;
        }

        // Lit les quatre chiffres hexadécimaux qui suivent « \u ». false s'il n'y en a pas quatre.
        bool ReadHex4(std::string_view json, size_t position, uint32_t& value)
        {
            if (position + 4 > json.size())
            {
                return false;
            }

            value = 0;
            for (size_t i = 0; i < 4; i++)
            {
                const int digit = HexValue(json[position + i]);
                if (digit < 0)
                {
                    return false;
                }

                value = value * 16 + static_cast<uint32_t>(digit);
            }

            return true;
        }

        // Écrit un caractère Unicode en UTF-8 : un à quatre octets selon son numéro.
        void AppendUtf8(std::string& text, uint32_t code)
        {
            if (code < 0x80)
            {
                text += static_cast<char>(code);
            }
            else if (code < 0x800)
            {
                text += static_cast<char>(0xC0 | (code >> 6));
                text += static_cast<char>(0x80 | (code & 0x3F));
            }
            else if (code < 0x10000)
            {
                text += static_cast<char>(0xE0 | (code >> 12));
                text += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                text += static_cast<char>(0x80 | (code & 0x3F));
            }
            else
            {
                text += static_cast<char>(0xF0 | (code >> 18));
                text += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
                text += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                text += static_cast<char>(0x80 | (code & 0x3F));
            }
        }

        // Décode la chaîne JSON qui commence à "position" (juste après son guillemet
        // ouvrant). Rend la position qui suit le guillemet fermant, ou npos si la chaîne
        // n'est pas terminée.
        size_t ReadString(std::string_view json, size_t position, std::string& text)
        {
            text.clear();
            while (position < json.size())
            {
                const char c = json[position++];
                if (c == '"')
                {
                    return position;
                }
                if (c != '\\')
                {
                    text += c;   // un octet ordinaire, y compris ceux d'un caractère accentué en UTF-8
                    continue;
                }
                if (position >= json.size())
                {
                    break;
                }

                const char escaped = json[position++];
                switch (escaped)
                {
                case 'n':
                case 'r':
                case 't':
                    text += ' ';   // une citation s'affiche d'un seul tenant
                    break;
                case 'u':
                {
                    uint32_t code = 0;
                    if (!ReadHex4(json, position, code))
                    {
                        return std::string_view::npos;
                    }

                    position += 4;
                    // Au-delà de 0xFFFF, JSON écrit le caractère en deux moitiés (« paire de
                    // substitution ») : une haute, de D800 à DBFF, puis une basse, de DC00 à DFFF.
                    uint32_t low = 0;
                    if (code >= 0xD800 && code <= 0xDBFF && position + 6 <= json.size() && json[position] == '\\' &&
                        json[position + 1] == 'u' && ReadHex4(json, position + 2, low) && low >= 0xDC00 && low <= 0xDFFF)
                    {
                        code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                        position += 6;
                    }

                    AppendUtf8(text, code);
                    break;
                }
                default:
                    text += escaped;   // \" \\ \/ : le caractère lui-même
                    break;
                }
            }

            return std::string_view::npos;
        }

        // Retire les espaces de début et de fin.
        std::string Trim(const std::string& text)
        {
            const size_t first = text.find_first_not_of(' ');
            if (first == std::string::npos)
            {
                return "";
            }

            return text.substr(first, text.find_last_not_of(' ') - first + 1);
        }
    }

    int ParseQuotes(std::string_view json, std::vector<std::string>& quotes)
    {
        constexpr std::string_view kKey = "\"content\"";
        int added = 0;
        size_t position = 0;
        while ((position = json.find(kKey, position)) != std::string_view::npos)
        {
            // Après le nom du champ : des espaces éventuelles, deux-points, puis la chaîne.
            position += kKey.size();
            while (position < json.size() && (json[position] == ' ' || json[position] == ':'))
            {
                position++;
            }
            if (position >= json.size() || json[position] != '"')
            {
                continue;   // la valeur n'est pas une chaîne : on passe au champ suivant
            }

            std::string text;
            position = ReadString(json, position + 1, text);
            if (position == std::string_view::npos)
            {
                break;   // réponse coupée au milieu d'une chaîne
            }

            text = Trim(text);
            if (!text.empty() && std::find(quotes.begin(), quotes.end(), text) == quotes.end())
            {
                quotes.push_back(text);
                added++;
            }
        }

        return added;
    }

} // namespace companion::wifi
