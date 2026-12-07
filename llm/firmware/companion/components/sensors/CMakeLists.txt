# =============================================================================
# components/sensors/CMakeLists.txt — Le composant "sensors" (module 5)
# =============================================================================
# Le capteur d'ambiance BME680 (température, humidité, qualité de l'air), avec un
# pilote écrit par nous :
#   Bme680Math         : les formules de la fiche technique de Bosch (aucun matériel)
#   Bme680             : le dialogue avec la puce par le bus I2C
#   AirQualityEstimator: transforme la mesure brute de gaz en « bas / moyen / haut »
#   EnvironmentService : mesure régulièrement et garde la dernière valeur
#   EnvironmentHistory : les mesures des dernières 24 heures (pour les courbes)
#   AirAlertPolicy     : décide quand la carte prévient d'elle-même (alerte d'aération)
#
# REQUIRES :
#   esp_driver_i2c : le bus I2C (i2c_master_transmit…)
#   esp_timer      : esp_timer_get_time(), l'horloge en microsecondes
#   nvs_flash      : la mémoire permanente (référence « air propre »)
# =============================================================================

idf_component_register(
    SRCS "Bme680Math.cpp"
         "Bme680.cpp"
         "AirQualityEstimator.cpp"
         "EnvironmentService.cpp"
         "EnvironmentHistory.cpp"
         "AirAlertPolicy.cpp"
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_i2c esp_timer nvs_flash
)
