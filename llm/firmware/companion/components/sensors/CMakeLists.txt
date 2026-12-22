# =============================================================================
# components/sensors/CMakeLists.txt — Le composant "sensors" (module 5)
# =============================================================================
# Le capteur d'ambiance BME680 (température, humidité, pression, qualité de l'air), avec un
# pilote écrit par nous :
#   Bme680Math         : les formules de la fiche technique de Bosch (aucun matériel)
#   Bme680             : le dialogue avec la puce par le bus I2C
#   AirQualityEstimator: transforme la mesure brute de gaz en « bas / moyen / haut »
#   PressureTrend      : le baromètre, la pression monte-t-elle ou baisse-t-elle ?
#   EnvironmentService : mesure régulièrement et garde la dernière valeur
#   EnvironmentHistory : les mesures des dernières 24 heures (pour les courbes)
#   HistoryStore       : le journal des mesures gardé en flash (survit au redémarrage)
#   PartitionStorage   : la partition de la flash où ce journal est écrit
#   AirAlertPolicy     : décide quand la carte prévient d'elle-même (alerte d'aération)
#   WindowWatch        : reconnaît une fenêtre restée ouverte à la chute de la température
#   Axp2101            : la puce d'énergie de la carte (USB, batterie), en lecture seule
#   PowerStatus        : ce que veulent dire les octets lus dans cette puce
#   MotionSensor       : le détecteur de mouvement infrarouge (type AM312), sur une broche
#
# Le dossier host_test contient quatre programmes d'essai (le journal, la pression et le
# baromètre, la fenêtre ouverte, l'alimentation) qui se compilent et se lancent sur PC ; ils ne font pas
# partie du firmware.
#
# REQUIRES :
#   esp_driver_i2c : le bus I2C (i2c_master_transmit…)
#   esp_driver_gpio: les broches d'entrée et leurs interruptions (détecteur de mouvement)
#   esp_timer      : esp_timer_get_time(), l'horloge en microsecondes
#   nvs_flash      : la mémoire permanente (référence « air propre »)
#   esp_partition  : lire, écrire et effacer une partition de la flash
# =============================================================================

idf_component_register(
    SRCS "MotionSensor.cpp" "Bme680Math.cpp"
         "Bme680.cpp"
         "AirQualityEstimator.cpp"
         "PressureTrend.cpp"
         "EnvironmentService.cpp"
         "EnvironmentHistory.cpp"
         "HistoryStore.cpp"
         "PartitionStorage.cpp"
         "AirAlertPolicy.cpp"
         "WindowWatch.cpp"
         "Axp2101.cpp"
         "PowerStatus.cpp"
         "MotionSensor.cpp"
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_i2c esp_driver_gpio esp_timer nvs_flash esp_partition
)
