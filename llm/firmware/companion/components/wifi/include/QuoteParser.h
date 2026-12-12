// ============================================================================
// QuoteParser.h — Lire les citations dans la réponse du service
// ============================================================================
// Le service de citations répond par un tableau JSON :
//
//   [{"content":"Le doute est le commencement de la sagesse.","author":"Aristote"}, ...]
//
// ESP-IDF 6 n'a pas de lecteur JSON intégré, et il n'en faut pas un complet pour si
// peu : cette fonction cherche chaque champ "content" et décode sa chaîne. Elle ne
// dépend d'aucun matériel : elle s'essaie sur PC (host_test/QuoteParserTest.cpp).
//
// Décoder une chaîne JSON, c'est défaire ses « échappements » : \" est un guillemet,
// \\ une barre oblique inverse, \n un retour à la ligne, et é le caractère de
// numéro 0xE9 (é), qu'il faut alors réécrire en UTF-8, le codage de la carte.
// ============================================================================
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace companion::wifi {

    // Ajoute à "quotes" le texte de chaque citation trouvée dans "json", dans l'ordre.
    // Les espaces de début et de fin sont retirés, un retour à la ligne devient une
    // espace, une citation vide ou déjà présente dans la liste est ignorée.
    // Rend le nombre de citations ajoutées.
    int ParseQuotes(std::string_view json, std::vector<std::string>& quotes);

} // namespace companion::wifi
