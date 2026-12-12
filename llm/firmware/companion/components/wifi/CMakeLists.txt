# =============================================================================
# components/wifi/CMakeLists.txt — Le composant "wifi"
# =============================================================================
#   WifiQrParser : lit le texte d'un code QR de partage Wi-Fi (traduction du C#)
#   WeatherService : position par l'adresse IP, puis météo (Open-Meteo)
#   HttpClient   : une requête HTTPS GET, commune à la météo et aux citations
#   QuoteParser, QuoteService : les citations du jour (lecture de la réponse, réserve en mémoire permanente)
#   WifiService  : connexion, diagnostic des échecs, réseau gardé en mémoire permanente
#
# REQUIRES :
#   esp_wifi  : les fonctions Wi-Fi. Sur l'ESP32-P4 elles sont relayées vers l'ESP32-C6
#               par le composant externe esp_hosted, qui s'installe tout seul au démarrage.
#   esp_netif : la pile réseau (adresse IP)
#   esp_event : la boucle d'événements (connexion, déconnexion, adresse obtenue)
#   nvs_flash : la mémoire permanente
#   esp_http_client, mbedtls : les requêtes HTTPS (position, météo) et la vérification des certificats
#   esp_timer : l'horloge, pour la durée de validité de la météo
# =============================================================================

idf_component_register(
    SRCS "WifiQrParser.cpp"
         "WeatherService.cpp"
         "ClockService.cpp"
         "HttpClient.cpp"
         "QuoteParser.cpp"
         "QuoteService.cpp"
         "WifiService.cpp"
    INCLUDE_DIRS "include"
    REQUIRES esp_wifi esp_netif esp_event nvs_flash esp_http_client mbedtls esp_timer
)
