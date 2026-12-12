// ============================================================================
// QuoteService.h — La réserve de citations du jour
// ============================================================================
// Une fois par jour, la carte demande une vingtaine de citations à un service public
// (https://api.bonjourr.fr/quotes/classic/fr), garde celles qui tiennent sur son écran
// et les range en mémoire permanente. L'horloge de veille en tire une au hasard chaque
// fois qu'elle apparaît.
//
// La réserve survit à un redémarrage et sert tant qu'elle n'est pas remplacée : sans
// Wi-Fi, ou si le service ne répond pas, la carte continue avec celle de la veille.
//
// Ce service ne sait rien de l'écran : c'est l'appelant qui lui dit, par une fonction,
// quelles citations sont assez courtes (≈ un Predicate<string> en C#).
// ============================================================================
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace companion::wifi {

    class QuoteService
    {
    public:
        // Rend true pour une citation à garder.
        using Filter = std::function<bool(const std::string&)>;

        // Nombre maximal de citations gardées, et taille maximale de la réserve en octets.
        static constexpr size_t kMaxQuotes = 20;
        static constexpr size_t kMaxBytes = 3500;

        // Au démarrage : relit la réserve gardée en mémoire permanente.
        void Load();

        // Télécharge de nouvelles citations (il faut le Wi-Fi ; l'appel bloque une à deux
        // secondes), garde celles que "keep" accepte et remplace la réserve. "day" est le
        // numéro du jour, noté avec elle. Rend false, sans toucher à la réserve, si le
        // service ne répond pas ou si aucune citation ne convient.
        bool Refresh(int32_t day, const Filter& keep);

        // Le jour de la réserve en cours ; -1 s'il n'y en a jamais eu.
        int32_t Day() const { return day_; }

        int Count() const { return static_cast<int>(quotes_.size()); }

        // Une citation tirée au hasard, différente de la précédente s'il y en a plusieurs.
        // Chaîne vide si la réserve est vide.
        std::string Next();

    private:
        void Save() const;

        std::vector<std::string> quotes_;
        int32_t day_ = -1;
        int last_ = -1;   // l'indice de la dernière citation rendue
    };

} // namespace companion::wifi
