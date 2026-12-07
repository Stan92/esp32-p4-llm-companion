# =============================================================================
# Composant "audio" : les sons de la carte
# =============================================================================
#   ToneSynth    : fabrique le signal d'une mélodie (calcul pur, sans matériel)
#   SoundService : joue les mélodies sur le haut-parleur, sans bloquer l'appelant
#
# REQUIRES : le pilote de la carte (puce audio ES8311 et haut-parleur).
# =============================================================================

idf_component_register(
    SRCS "ToneSynth.cpp"
         "SoundService.cpp"
    INCLUDE_DIRS "include"
    REQUIRES waveshare__esp32_p4_wifi6_touch_lcd_3_5 esp_timer
)
