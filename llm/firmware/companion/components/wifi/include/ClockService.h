// ============================================================================
// ClockService.h — La date et l'heure, obtenues par Internet
// ============================================================================
// La carte n'a pas de pile pour garder l'heure : à chaque démarrage, son horloge
// repart de zéro. Une fois le Wi-Fi connecté, elle demande l'heure à un serveur
// de temps (protocole « NTP ») et règle son horloge interne.
//
// Le serveur donne l'heure UNIVERSELLE (UTC). Pour l'heure locale, il faut le
// décalage du lieu (une heure en hiver à Paris, deux en été) : c'est le service
// météo qui le fournit, avec la position.
//
// Comparaison C# : DateTime.UtcNow, puis TimeZoneInfo pour passer à l'heure locale.
// ============================================================================
#pragma once

#include <cstdint>
#include <string>

namespace companion::wifi {

    class ClockService
    {
    public:
        // Lance la synchronisation en arrière-plan. À appeler une fois le Wi-Fi connecté ;
        // les appels suivants sont sans effet. L'heure arrive une à deux secondes plus tard.
        void Start();

        // Règle l'horloge à la main, quand il n'y a pas d'Internet pour le faire : l'heure
        // est alors donnée par le téléphone qui ouvre la page web de la carte.
        //   epochSeconds : secondes écoulées depuis le 1er janvier 1970, heure universelle.
        // Une heure venue plus tard d'Internet la remplacera.
        void SetManually(uint32_t epochSeconds);

        // L'horloge a-t-elle été réglée ? (Avant, la carte se croit en 1970.)
        bool IsSet() const;

        // La date et l'heure locales, sous la forme « Lun 7 Déc · 14:32 ».
        // Renvoie une chaîne vide tant que l'horloge n'est pas réglée.
        //   utcOffsetSeconds : le décalage du lieu par rapport à l'heure universelle.
        std::string Format(int utcOffsetSeconds) const;

        // Les deux moitiés, séparément : « Lun 7 Déc » et « 14:32 » (pour l'horloge de veille).
        std::string FormatDate(int utcOffsetSeconds) const;
        std::string FormatTime(int utcOffsetSeconds) const;

        // Le nombre de secondes écoulées depuis minuit, heure locale (0 à 86 399) : de quoi
        // placer les trois aiguilles de l'horloge analogique. -1 tant que l'horloge n'est pas réglée.
        int SecondsOfDay(int utcOffsetSeconds) const;

        // Le nom abrégé du jour de la semaine dans "daysAhead" jours (0 = aujourd'hui) :
        // « Lun », « Mar »… Chaîne vide tant que l'horloge n'est pas réglée.
        std::string DayName(int utcOffsetSeconds, int daysAhead) const;

    private:
        bool started_ = false;
    };

} // namespace companion::wifi
