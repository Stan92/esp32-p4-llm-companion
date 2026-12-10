# =============================================================================
# components/web/CMakeLists.txt — Le composant "web"
# =============================================================================
# La page web de la carte : un petit serveur qui montre les mesures du moment,
# les courbes des dernières 24 heures et donne le journal à télécharger.
#   WebServer : le serveur et ses quatre adresses
#   page.html : la page (styles et programme compris), rangée telle quelle dans
#               le firmware par EMBED_TXTFILES
#
# REQUIRES :
#   esp_http_server : le serveur web d'ESP-IDF
#   sensors         : HistorySample, le format d'une mesure datée
# =============================================================================

idf_component_register(
    SRCS "WebServer.cpp"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_server sensors
    EMBED_TXTFILES "page.html"
)
