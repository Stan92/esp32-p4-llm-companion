// ============================================================================
// MarkerFormatter.h — Remplace les marqueurs d'une phrase par les vraies valeurs
// ============================================================================
// Le modèle écrit « Il fait <TEMP> ici. » ; l'écran doit afficher
// « Il fait 22 degrés ici. ». Cette classe fait le remplacement, accorde l'unité
// (1 degré, 22 degrés) et REFUSE toute phrase douteuse : un chiffre écrit par le
// modèle, un marqueur inconnu, un marqueur sans valeur.
//
// C'est la traduction ligne à ligne de la classe C# du même nom :
//     llm\pc\LlmLab.DatasetGenerator\MarkerFormatter.cs
// Toute modification d'un côté doit être reportée de l'autre. Les deux se
// comparent avec :  dotnet run --project LlmLab.DatasetGenerator -- -c journal.log
// ============================================================================
#pragma once

#include <optional>      // std::optional : « une valeur, ou rien » (≈ string? en C#)
#include <string>
#include <string_view>   // std::string_view : une vue sur du texte, sans copie (≈ ReadOnlySpan<char>)

namespace companion::agents {

    // Classe sans état : que des méthodes statiques (≈ « static class » en C#).
    class MarkerFormatter
    {
    public:
        // Remplace les marqueurs de "phrase" par les valeurs lues dans "input",
        // l'entrée donnée au modèle : « <intent=confort;temp=22;hum=45> ».
        //
        // Retour : la phrase finale, ou std::nullopt (« rien ») si la phrase est refusée.
        // Comparaison C# : là-bas, la méthode s'appelle TryFormat et rend un bool plus
        // un paramètre « out ». En C++ moderne, std::optional dit la même chose en une valeur.
        //
        // "problem" (facultatif) : si l'adresse d'une chaîne est donnée, elle reçoit la
        // raison du refus, pour les logs.
        static std::optional<std::string> Format(std::string_view phrase, std::string_view input,
                                                 std::string* problem = nullptr);

        // L'espace insécable (U+00A0) placée entre le nombre et l'unité, écrite en UTF-8
        // (deux octets) : l'écran ne coupe jamais la ligne entre « 22 » et « degrés ».
        static constexpr const char* kNoBreakSpace = "\xC2\xA0";

        // Interdit de créer un objet de cette classe : elle n'a que des méthodes statiques.
        MarkerFormatter() = delete;
    };

} // namespace companion::agents
