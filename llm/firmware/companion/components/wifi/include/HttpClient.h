// ============================================================================
// HttpClient.h — Une requête HTTPS « GET », toute simple
// ============================================================================
// Les services qui interrogent Internet (la météo, les citations) font tous la même
// chose : demander une adresse, recevoir un texte court (du JSON), le lire. Cette
// fonction regroupe la partie commune (≈ HttpClient.GetStringAsync en C#, mais
// bloquante : elle ne rend la main qu'une fois la réponse reçue, ou le délai dépassé).
//
// Le certificat du site est vérifié avec le lot d'autorités fourni par ESP-IDF.
// ============================================================================
#pragma once

#include <cstddef>
#include <string>

namespace companion::wifi {

    // Requête GET. Rend true si le serveur a répondu « 200 OK » ; "body" reçoit alors la
    // réponse. "maxBody" borne la mémoire utilisée : ce qui dépasse est ignoré, et la
    // réponse, tronquée, sera sans doute illisible pour l'appelant.
    bool HttpGet(const char* url, std::string& body, size_t maxBody = 4096);

} // namespace companion::wifi
