// ============================================================================
// MarkerFormatter.cpp — Traduction C++ de LlmLab.DatasetGenerator\MarkerFormatter.cs
// ============================================================================
// Les fonctions sont dans le même ordre et portent les mêmes noms qu'en C# :
// ouvrir les deux fichiers côte à côte pour comparer.
//
// Rappel sur le texte en C++ : une std::string contient des OCTETS, pas des
// caractères. En UTF-8, « é » occupe 2 octets. Ici ce n'est pas gênant : tous les
// caractères que l'on cherche (< > . ! ? chiffres, majuscules) sont en ASCII,
// donc sur un seul octet, et aucun octet d'un caractère accentué ne peut être
// confondu avec eux (ils valent tous 128 ou plus).
// ============================================================================
#include "MarkerFormatter.h"

#include <vector>

namespace companion::agents {

    // "namespace { ... }" sans nom : tout ce qui est dedans est privé à ce fichier
    // (≈ « private static » ou « file » en C#).
    namespace {

        // Nombre maximal de chiffres d'une valeur : au-delà, la valeur est jugée aberrante.
        constexpr int kMaxDigits = 4;

        // La règle d'écriture d'un marqueur (≈ le « record struct Rule » du C#).
        struct Rule
        {
            std::string_view marker;     // nom sans les chevrons : "TEMP_EXT"
            std::string_view singular;   // unité pour -1, 0 et 1
            std::string_view plural;     // unité dans les autres cas
            std::string_view zeroText;   // texte complet pour 0 ("aucun Pomodoro"), vide s'il n'y en a pas
            bool allowNegative;          // true si une valeur négative a un sens (une température)
        };

        // La table des règles : une ligne par marqueur. MÊME contenu que dans le C#.
        // constexpr : le tableau est construit à la compilation et rangé dans la flash.
        constexpr Rule kRules[] = {
            {"TEMP",      "degr\xC3\xA9", "degr\xC3\xA9s", "",               true},
            {"TEMP_EXT",  "degr\xC3\xA9", "degr\xC3\xA9s", "",               true},
            {"TEMP_MIN",  "degr\xC3\xA9", "degr\xC3\xA9s", "",               true},
            {"TEMP_MAX",  "degr\xC3\xA9", "degr\xC3\xA9s", "",               true},
            {"RISQUE",    "%",            "%",             "",               false},
            {"HUM",       "%",            "%",             "",               false},
            {"MIN",       "minute",       "minutes",       "",               false},
            {"PAUSE",     "minute",       "minutes",       "",               false},
            {"POMODOROS", "Pomodoro",     "Pomodoros",     "aucun Pomodoro", false},
        };
        // "\xC3\xA9" : les deux octets UTF-8 de « é », écrits en toutes lettres pour ne pas
        // dépendre de l'encodage dans lequel ce fichier est enregistré.

        // Un champ de l'entrée : « temp=22 » (≈ le « record struct Field » du C#).
        // Ce sont des vues sur le texte de l'entrée : rien n'est copié.
        struct Field
        {
            std::string_view name;
            std::string_view value;
        };

        bool IsAsciiDigit(char c) { return c >= '0' && c <= '9'; }
        bool IsAsciiUpper(char c) { return c >= 'A' && c <= 'Z'; }
        bool IsAsciiLower(char c) { return c >= 'a' && c <= 'z'; }

        // Découpe l'entrée « <intent=nom;champ=valeur;…> » en champs (≈ ExampleFormat.ParseInput).
        // Retour : false si l'entrée est mal formée.
        bool ParseInput(std::string_view input, std::vector<Field>& fields)
        {
            constexpr std::string_view prefix = "<intent=";
            if (input.size() < prefix.size() + 1 || input.substr(0, prefix.size()) != prefix || input.back() != '>')
            {
                return false;
            }

            // Le texte entre « <intent= » et le « > » final.
            std::string_view rest = input.substr(prefix.size(), input.size() - prefix.size() - 1);

            bool first = true;   // le premier morceau est le nom de l'intention, pas un champ
            while (true)
            {
                // npos : la valeur que rend find() quand il ne trouve rien (≈ -1 pour IndexOf).
                const size_t separator = rest.find(';');
                const std::string_view part = rest.substr(0, separator);

                if (first)
                {
                    if (part.empty()) { return false; }   // intention vide
                    first = false;
                }
                else
                {
                    const size_t equals = part.find('=');
                    if (equals == std::string_view::npos || equals == 0 || equals == part.size() - 1)
                    {
                        return false;   // champ sans « = », sans nom ou sans valeur
                    }

                    fields.push_back({part.substr(0, equals), part.substr(equals + 1)});
                }

                if (separator == std::string_view::npos) { break; }
                rest = rest.substr(separator + 1);
            }

            return true;
        }

        // Un nom de marqueur : une majuscule, puis des majuscules ou des « _ ».
        bool IsMarkerName(std::string_view name)
        {
            if (name.empty() || !IsAsciiUpper(name[0]))
            {
                return false;
            }

            for (char letter : name)
            {
                if (!IsAsciiUpper(letter) && letter != '_')
                {
                    return false;
                }
            }

            return true;
        }

        // Cherche la règle d'un marqueur ; nullptr s'il est inconnu.
        const Rule* FindRule(std::string_view name)
        {
            for (const Rule& rule : kRules)
            {
                if (rule.marker == name)
                {
                    return &rule;   // l'adresse de la ligne du tableau
                }
            }

            return nullptr;
        }

        // Cherche la valeur du champ dont le nom est celui du marqueur en minuscules :
        // <TEMP_EXT> lit le champ temp_ext. Retour : nullptr si le champ est absent.
        const Field* FindValue(const std::vector<Field>& fields, std::string_view markerName)
        {
            for (const Field& field : fields)
            {
                if (field.name.size() != markerName.size())
                {
                    continue;
                }

                bool same = true;
                for (size_t i = 0; i < markerName.size(); i++)
                {
                    // Passage en minuscule d'une lettre ASCII : 'A' + 32 = 'a'.
                    const char lower = IsAsciiUpper(markerName[i])
                        ? static_cast<char>(markerName[i] + ('a' - 'A'))
                        : markerName[i];
                    if (field.name[i] != lower) { same = false; break; }
                }

                if (same) { return &field; }
            }

            return nullptr;
        }

        // Lit un entier écrit simplement : un « - » facultatif, puis 1 à 4 chiffres.
        bool TryParseValue(std::string_view raw, int& value)
        {
            value = 0;
            const bool negative = !raw.empty() && raw[0] == '-';
            const size_t start = negative ? 1 : 0;
            const size_t digits = raw.size() - start;
            if (digits < 1 || digits > static_cast<size_t>(kMaxDigits))
            {
                return false;
            }

            for (size_t i = start; i < raw.size(); i++)
            {
                if (!IsAsciiDigit(raw[i]))
                {
                    return false;
                }

                // '7' - '0' = 7 : la position du caractère par rapport à '0' donne le chiffre.
                value = value * 10 + (raw[i] - '0');
            }

            if (negative)
            {
                value = -value;
            }

            return true;
        }

        // Écrit une valeur avec son unité accordée : « 1 degré », « 22 degrés », « aucun Pomodoro ».
        std::string FormatValue(const Rule& rule, int value)
        {
            if (value == 0 && !rule.zeroText.empty())
            {
                return std::string(rule.zeroText);
            }

            // En français, l'unité reste au singulier tant que la valeur est strictement
            // entre -2 et 2 : « 0 degré », « -1 degré », mais « 2 degrés » et « -3 degrés ».
            const bool singular = value > -2 && value < 2;

            std::string text = std::to_string(value);   // int → texte (≈ value.ToString())
            text += MarkerFormatter::kNoBreakSpace;
            text += singular ? rule.singular : rule.plural;
            return text;
        }

        // Sommes-nous au début d'une phrase ? Oui si rien n'est encore écrit, ou si le
        // dernier caractère écrit (espaces ignorées) est un point, un « ! » ou un « ? ».
        bool IsSentenceStart(const std::string& written)
        {
            // Parcours à l'envers. size_t ne peut pas être négatif : on compte de size() à 1.
            for (size_t i = written.size(); i > 0; i--)
            {
                const char letter = written[i - 1];
                if (letter == ' ')
                {
                    continue;
                }

                return letter == '.' || letter == '!' || letter == '?';
            }

            return true;
        }

        // Note la raison d'un refus (si l'appelant a donné une chaîne) et rend « rien ».
        std::nullopt_t Refuse(std::string* problem, std::string reason)
        {
            if (problem != nullptr)
            {
                *problem = std::move(reason);   // move : cède le contenu au lieu de le copier
            }

            return std::nullopt;
        }

    } // namespace (privé)

    std::optional<std::string> MarkerFormatter::Format(std::string_view phrase, std::string_view input,
                                                       std::string* problem)
    {
        std::vector<Field> fields;
        if (!ParseInput(input, fields))
        {
            return Refuse(problem, "entree mal formee");
        }

        std::string builder;               // ≈ StringBuilder : std::string est modifiable en C++
        builder.reserve(phrase.size() + 32);   // réserve la place d'avance : moins d'allocations

        size_t position = 0;
        while (position < phrase.size())
        {
            const char current = phrase[position];

            // Règle 1 : aucun chiffre. Le modèle n'en a jamais vu dans une phrase ; s'il en
            // écrit un, il l'a inventé.
            if (IsAsciiDigit(current))
            {
                return Refuse(problem, "contient un chiffre");
            }

            // Un « > » rencontré ici n'a pas de « < » devant lui.
            if (current == '>')
            {
                return Refuse(problem, "contient un chevron isole");
            }

            if (current != '<')
            {
                builder += current;
                position++;
                continue;
            }

            // Un « < » : on cherche le « > » qui ferme le marqueur.
            const size_t close = phrase.find('>', position + 1);
            if (close == std::string_view::npos)
            {
                return Refuse(problem, "contient un chevron isole");
            }

            // substr(début, longueur) : attention, le second paramètre est une LONGUEUR,
            // pas une position de fin comme dans la tranche [a..b] du C#.
            const std::string_view name = phrase.substr(position + 1, close - position - 1);
            if (!IsMarkerName(name))
            {
                return Refuse(problem, "contient un marqueur mal ecrit : <" + std::string(name) + ">");
            }

            // Règle 2 : le marqueur doit être connu.
            const Rule* rule = FindRule(name);
            if (rule == nullptr)
            {
                return Refuse(problem, "contient un marqueur inconnu : <" + std::string(name) + ">");
            }

            // Règle 3 : sa valeur doit être dans l'entrée.
            const Field* field = FindValue(fields, name);
            if (field == nullptr)
            {
                return Refuse(problem, "utilise <" + std::string(name) + ">, dont la valeur manque");
            }

            int value = 0;
            if (!TryParseValue(field->value, value) || (value < 0 && !rule->allowNegative))
            {
                return Refuse(problem, "utilise <" + std::string(name) + ">, dont la valeur n'est pas un nombre acceptable");
            }

            std::string replacement = FormatValue(*rule, value);

            // « aucun Pomodoro » en début de phrase prend une majuscule : « Aucun Pomodoro. »
            if (IsAsciiLower(replacement[0]) && IsSentenceStart(builder))
            {
                replacement[0] = static_cast<char>(replacement[0] - ('a' - 'A'));
            }

            builder += replacement;
            position = close + 1;
        }

        return builder;   // converti automatiquement en std::optional<std::string>
    }

} // namespace companion::agents
