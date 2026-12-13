# =============================================================================
# components/web/CMakeLists.txt — Le composant "web"
# =============================================================================
# La page web de la carte : un petit serveur qui montre les mesures du moment,
# les courbes des dernières 24 heures et donne le journal à télécharger.
#   WebServer  : le serveur et ses adresses
#   CaptiveDns : le serveur de noms du réseau que la carte crée quand elle n'a pas
#                de Wi-Fi ; il fait s'ouvrir la page toute seule sur le téléphone
#   page.html  : la page (styles et programme compris), rangée telle quelle dans
#                le firmware par EMBED_TXTFILES
#   wifi.html  : la page « Wi-Fi », par laquelle on donne à la carte le réseau de la
#                maison ; rangée de la même façon
#
# REQUIRES :
#   esp_http_server : le serveur web d'ESP-IDF
#   sensors         : HistorySample, le format d'une mesure datée
#   lwip            : les prises réseau (socket, recvfrom, sendto) du serveur de noms
# =============================================================================

idf_component_register(
    SRCS "WebServer.cpp" "CaptiveDns.cpp"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_server sensors
    PRIV_REQUIRES lwip
    EMBED_TXTFILES "page.html" "wifi.html" "capot.html"
)
