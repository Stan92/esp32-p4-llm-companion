// ============================================================================
// ReminderList.h — Les rappels à heure fixe
// ============================================================================
// Trois rappels au plus, chacun avec une heure, des jours et un texte court
// (« Médicament », « Sortir les poubelles »). À l'heure dite, la carte affiche le texte
// comme un message et joue un son.
//
// Ce fichier ne contient que la logique : quels rappels sont dus à cet instant ? Il ne
// connaît ni l'horloge de la carte, ni l'écran, ni la mémoire permanente ; on lui donne
// l'heure, il répond. Il peut donc être essayé sur un PC (host_test/ReminderTest.cpp).
//
// L'heure est donnée en « secondes locales » : le nombre de secondes depuis le 1er janvier
// 1970, décalage horaire du lieu compris. Le quotient par 86 400 est le numéro du jour, le
// reste est l'heure dans la journée.
//
// Règles :
//   - un rappel est dû quand son heure tombe entre deux appels de Update (la carte
//     l'appelle chaque seconde) ;
//   - un rappel manqué n'est pas rattrapé : si la carte était éteinte, ou si l'horloge a
//     sauté de plus d'une minute, l'heure franchie est perdue ;
//   - un rappel sans texte ne sonne pas.
//
// (≈ une classe C# sans dépendance, que l'on testerait avec xUnit en lui passant l'heure.)
// ============================================================================
#pragma once

#include <array>
#include <cstdint>
#include <cstdlib>       // std::atoi
#include <string>
#include <string_view>

namespace companion::tools
{
    struct Reminder
    {
        bool enabled = false;
        int hour = 8;                 // 0 à 23
        int minute = 0;               // 0 à 59
        uint8_t days = 0b1111111;     // un bit par jour : bit 0 = lundi … bit 6 = dimanche
        std::string text;             // ce que la carte affichera
    };

    class ReminderList
    {
    public:
        static constexpr int kCount = 3;          // nombre de rappels
        static constexpr int kLateSeconds = 60;   // au-delà, une heure franchie est perdue

        const Reminder& At(int index) const { return reminders_[static_cast<size_t>(index)]; }

        // Remplace un rappel. Les valeurs hors bornes sont ramenées dans les bornes ; les
        // caractères qui serviraient de séparateur à Serialize deviennent des espaces.
        // false si le numéro n'existe pas.
        bool Set(int index, const Reminder& reminder)
        {
            if (index < 0 || index >= kCount)
            {
                return false;
            }

            Reminder kept = reminder;
            kept.hour = kept.hour < 0 ? 0 : kept.hour > 23 ? 23 : kept.hour;
            kept.minute = kept.minute < 0 ? 0 : kept.minute > 59 ? 59 : kept.minute;
            kept.days &= 0b1111111;
            for (char& letter : kept.text)
            {
                if (letter == '|' || letter == '\n' || letter == '\r')
                {
                    letter = ' ';
                }
            }

            reminders_[static_cast<size_t>(index)] = kept;
            return true;
        }

        // À appeler régulièrement avec l'heure locale. Rend les rappels dus depuis l'appel
        // précédent, un bit par rappel (bit 0 = le premier) ; 0 = aucun.
        int Update(int64_t localSeconds)
        {
            const int64_t previous = previous_;
            const bool usable = started_ && localSeconds > previous && localSeconds - previous <= kLateSeconds;
            started_ = true;
            previous_ = localSeconds;
            if (!usable)
            {
                return 0;   // premier appel, horloge qui recule, ou saut trop grand
            }

            int due = 0;
            const int64_t day = localSeconds / 86400;
            for (int index = 0; index < kCount; index++)
            {
                const Reminder& reminder = reminders_[static_cast<size_t>(index)];
                if (!reminder.enabled || reminder.text.empty())
                {
                    continue;
                }

                // L'instant du rappel aujourd'hui. L'intervalle regardé dure une minute au
                // plus : il ne peut contenir que l'instant du jour en cours.
                const int64_t instant = day * 86400 + reminder.hour * 3600 + reminder.minute * 60;
                const bool dayChosen = (reminder.days >> Weekday(instant)) & 1;
                if (dayChosen && instant > previous && instant <= localSeconds)
                {
                    due |= 1 << index;
                }
            }

            return due;
        }

        // Le jour de la semaine d'un instant : 0 = lundi … 6 = dimanche.
        // Le 1er janvier 1970 (jour 0) était un jeudi, d'où le « + 3 ».
        static int Weekday(int64_t localSeconds)
        {
            return static_cast<int>((localSeconds / 86400 + 3) % 7);
        }

        // Les rappels en texte, pour la mémoire permanente : une ligne par rappel,
        // « actif|heure|minute|jours|texte ».
        std::string Serialize() const
        {
            std::string text;
            for (const Reminder& reminder : reminders_)
            {
                text += reminder.enabled ? "1|" : "0|";
                text += std::to_string(reminder.hour) + "|" + std::to_string(reminder.minute) + "|" +
                        std::to_string(reminder.days) + "|" + reminder.text + "\n";
            }

            return text;
        }

        // Relit ce qu'a écrit Serialize. Une ligne illisible laisse son rappel tel quel.
        void Deserialize(std::string_view text)
        {
            for (int index = 0; index < kCount && !text.empty(); index++)
            {
                const size_t end = text.find('\n');
                std::string_view line = text.substr(0, end);
                text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);

                // Quatre nombres séparés par « | », puis le texte jusqu'au bout de la ligne.
                int numbers[4] = {};
                bool readable = true;
                for (int& number : numbers)
                {
                    const size_t bar = line.find('|');
                    if (bar == std::string_view::npos)
                    {
                        readable = false;
                        break;
                    }
                    number = std::atoi(std::string(line.substr(0, bar)).c_str());
                    line = line.substr(bar + 1);
                }

                if (readable)
                {
                    Reminder reminder;
                    reminder.enabled = numbers[0] != 0;
                    reminder.hour = numbers[1];
                    reminder.minute = numbers[2];
                    reminder.days = static_cast<uint8_t>(numbers[3]);
                    reminder.text = std::string(line);
                    Set(index, reminder);
                }
            }
        }

    private:
        std::array<Reminder, kCount> reminders_;
        bool started_ = false;    // faux jusqu'au premier Update : pas d'heure précédente
        int64_t previous_ = 0;    // l'heure du dernier Update
    };
}
