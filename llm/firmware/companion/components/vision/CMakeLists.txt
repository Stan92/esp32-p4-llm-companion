# =============================================================================
# components/vision/CMakeLists.txt — Le composant "vision" (Wi-Fi par code QR)
# =============================================================================
# Ce que la carte voit :
#   Camera    : met la caméra en route et rend des images en niveaux de gris
#   QrScanner : cherche et lit un code QR dans une image (bibliothèque quirc)
#
# REQUIRES :
#   espressif__quirc     : le lecteur de codes QR (composant externe)
#   espressif__esp_video : le pilote vidéo d'Espressif (caméra MIPI-CSI + traitement d'image).
#                          Composant externe : son nom porte le préfixe de son éditeur.
#   waveshare__esp32_p4_wifi6_touch_lcd_3_5 : le BSP, pour le bus I2C déjà ouvert par l'écran
#   esp_mm : esp_cache_get_alignment(), l'alignement exigé pour les tampons d'image
# =============================================================================

idf_component_register(
    SRCS "Camera.cpp"
         "QrScanner.cpp"
    INCLUDE_DIRS "include"
    REQUIRES espressif__esp_video espressif__quirc waveshare__esp32_p4_wifi6_touch_lcd_3_5 esp_mm
)
