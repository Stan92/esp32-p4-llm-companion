// ============================================================================
// WindowTest.cpp — Essai sur PC de la détection « fenêtre ouverte »
// ============================================================================
// WindowWatch n'a besoin d'aucun matériel : on lui donne des températures et des
// heures, il dit ce qu'il en conclut. Ce programme lui rejoue des scénarios (une
// pièce calme, une fenêtre ouverte puis refermée, une fenêtre oubliée) et vérifie
// les événements qu'il rend.
//
// Compilation et lancement (g++ sous Linux ou WSL, depuis ce dossier) :
//
//   g++ -std=c++20 -Wall -Wextra -I../include WindowTest.cpp ../WindowWatch.cpp -o window_test
//   ./window_test
//
// Le programme affiche une ligne par vérification et se termine par le code 0
// si tout est juste, 1 sinon.
// ============================================================================
#include <cstdio>
#include <string>

#include "WindowWatch.h"

using companion::sensors::WindowEvent;
using companion::sensors::WindowWatch;

static int failures = 0;

static void Check(bool ok, const char* name)
{
    std::printf("%s  %s\n", ok ? "ok    " : "ECHEC ", name);
    if (!ok)
    {
        ++failures;
    }
}

// Rejoue un scénario : une mesure toutes les 10 secondes, comme sur la carte.
// Le scénario est une suite de paliers (durée en minutes, pente en degrés par minute).
// Rend la suite des événements sous forme de lettres avec la minute où ils se
// produisent : « O12 R27 R42 F60 » (Ouverte, Rappel, Fermée).
struct Step
{
    int minutes;
    float degreesPerMinute;
};

static std::string Play(WindowWatch& watch, std::initializer_list<Step> steps, float start = 24.0f)
{
    std::string events;
    float celsius = start;
    int64_t second = 5000;   // une heure de départ quelconque
    const int64_t origin = second;
    for (const Step& step : steps)
    {
        for (int i = 0; i < step.minutes * 6; i++)
        {
            // Un peu de bruit d'une mesure à l'autre, comme le vrai capteur.
            const float noise = (i % 2 == 0) ? 0.03f : -0.03f;
            const WindowEvent event = watch.Add(second, celsius + noise);
            if (event != WindowEvent::None)
            {
                const char letter = event == WindowEvent::Opened ? 'O' : event == WindowEvent::Reminder ? 'R' : 'F';
                events += (events.empty() ? "" : " ");
                events += letter + std::to_string((second - origin) / 60);
            }

            celsius += step.degreesPerMinute / 6.0f;
            second += 10;
        }
    }

    return events;
}

int main()
{
    // Une pièce calme : la température dérive de 0,4 degré en dix minutes, dans un sens
    // puis dans l'autre. C'est le maximum observé fenêtres fermées : aucun événement.
    {
        WindowWatch watch;
        const std::string events = Play(watch, {{60, 0.0f}, {30, -0.04f}, {30, 0.04f}, {60, 0.0f}});
        Check(events.empty(), "piece calme : aucun evenement");
    }

    // La fenêtre de l'essai réel : 1,6 degré perdu en 15 minutes, puis refermée. L'ouverture
    // est vue quand 1 degré est perdu (vers la dixième minute), la fermeture quand la
    // pièce a regagné 0,5 degré. Pas de rappel : elle n'est pas restée ouverte assez longtemps.
    {
        WindowWatch watch;
        const std::string events = Play(watch, {{30, 0.0f}, {15, -0.107f}, {30, 0.1f}});
        std::printf("        (%s)\n", events.c_str());
        Check(events.size() >= 2 && events[0] == 'O' && events.find('R') == std::string::npos &&
              events.find('F') != std::string::npos, "fenetre ouverte un quart d'heure : ouverte puis fermee, sans rappel");
        Check(!watch.IsOpen() && watch.OpenMinutes() == 0, "fenetre refermee : plus suivie");
    }

    // Une aération franche : 5 degrés perdus en 5 minutes. Vue dès la deuxième minute.
    {
        WindowWatch watch;
        const std::string events = Play(watch, {{30, 0.0f}, {5, -1.0f}});
        std::printf("        (%s)\n", events.c_str());
        Check(events == "O31" || events == "O32", "chute brutale : vue en deux minutes");
        Check(watch.IsOpen(), "chute brutale : fenetre suivie");
    }

    // La fenêtre oubliée : la température chute, puis reste basse. Deux rappels, à un
    // quart d'heure d'écart, puis plus rien ; le suivi s'arrête au bout de deux heures.
    {
        WindowWatch watch;
        const std::string events = Play(watch, {{30, 0.0f}, {10, -0.3f}, {150, 0.0f}});
        std::printf("        (%s)\n", events.c_str());
        int reminders = 0;
        for (const char c : events)
        {
            reminders += c == 'R' ? 1 : 0;
        }

        Check(reminders == 2, "fenetre oubliee : deux rappels, pas un de plus");
        Check(events.back() != 'R' && events.find('F') != std::string::npos && !watch.IsOpen(),
              "fenetre oubliee : suivi arrete au bout de deux heures");
    }

    // Fenêtre ouverte, l'air entre par à-coups : la température perd 3,5 degrés, puis fait
    // des vagues d'un demi-degré pendant une demi-heure. Ce ne sont pas des fermetures :
    // la fenêtre reste suivie et les deux rappels arrivent.
    {
        WindowWatch watch;
        const std::string events = Play(watch, {{30, 0.0f}, {7, -0.5f}, {4, 0.15f}, {4, -0.15f}, {4, 0.15f}, {4, -0.15f},
                                                {4, 0.15f}, {4, -0.15f}, {10, 0.0f}});
        std::printf("        (%s)\n", events.c_str());
        int reminders = 0;
        for (const char c : events)
        {
            reminders += c == 'R' ? 1 : 0;
        }

        Check(events.find('F') == std::string::npos && reminders == 2 && watch.IsOpen(),
              "vagues d'un demi-degre fenetre ouverte : pas de fausse fermeture");
    }

    // La courbe mesurée dans une vraie pièce, fenêtre ouverte vingt minutes : 4,3 degrés
    // perdus en cinq minutes, 2,2 regagnés tout seuls, un palier, puis la fenêtre est
    // refermée et la pièce revient à sa température. Un rappel au bout d'un quart d'heure,
    // et la fermeture n'est vue qu'à la fin, pas pendant la remontée du milieu.
    {
        WindowWatch watch;
        const std::string events =
            Play(watch, {{30, 0.0f}, {5, -0.86f}, {5, 0.44f}, {10, 0.0f}, {5, 0.4f}, {10, 0.06f}}, 22.9f);
        std::printf("        (%s)\n", events.c_str());
        const size_t reminder = events.find('R');
        const size_t closed = events.find('F');
        Check(events[0] == 'O' && reminder != std::string::npos && closed != std::string::npos && reminder < closed &&
              events.find('R', reminder + 1) == std::string::npos && events.find("F5") != std::string::npos,
              "courbe reelle : ouverte, un rappel, fermee seulement une fois refermee");
    }

    // Refermée puis rouverte : un nouveau suivi, avec ses propres rappels.
    {
        WindowWatch watch;
        const std::string events =
            Play(watch, {{30, 0.0f}, {5, -0.6f}, {10, 0.27f}, {5, -0.6f}, {20, 0.0f}});
        std::printf("        (%s)\n", events.c_str());
        int opened = 0;
        for (const char c : events)
        {
            opened += c == 'O' ? 1 : 0;
        }

        Check(opened == 2 && events.back() != 'O', "refermee puis rouverte : deux ouvertures, et un rappel pour la seconde");
    }

    // Un trou dans les mesures (capteur muet dix minutes) pendant que la pièce refroidit
    // lentement : les valeurs d'avant le trou ne sont pas comparées à celles d'après.
    {
        WindowWatch watch;
        for (int i = 0; i < 20 * 6; i++)
        {
            watch.Add(1000 + i * 10, 24.0f);
        }

        bool event = false;
        for (int i = 0; i < 20 * 6; i++)
        {
            event = event || watch.Add(1000 + 30 * 60 + i * 10, 22.5f) != WindowEvent::None;
        }

        Check(!event, "trou dans les mesures : pas de fausse ouverture");
    }

    // Une valeur aberrante est ignorée.
    {
        WindowWatch watch;
        bool event = false;
        for (int i = 0; i < 30 * 6; i++)
        {
            event = event || watch.Add(1000 + i * 10, i == 90 ? -200.0f : 24.0f) != WindowEvent::None;
        }

        Check(!event, "valeur aberrante ignoree");
    }

    std::printf("%s (%d echec(s))\n", failures == 0 ? "TOUT EST JUSTE" : "DES ESSAIS ECHOUENT", failures);
    return failures == 0 ? 0 : 1;
}
