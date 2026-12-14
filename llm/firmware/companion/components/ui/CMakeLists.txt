# =============================================================================
# components/ui/CMakeLists.txt — Le composant "ui"
# =============================================================================
# L'écran du compagnon. C'est le seul composant qui connaît LVGL et le pilote
# de la carte : le reste du firmware n'utilise que la classe CompanionScreen.
#
# EMBED_FILES : les fichiers de police sont intégrés tels quels dans le firmware.
# Pour chacun, le compilateur crée deux symboles (_binary_Inter_400_ttf_start et
# _end, par exemple) qui donnent l'adresse de son premier et de son dernier octet.
# Comparaison C# : une « ressource incorporée » (EmbeddedResource).
#
# display_start.c est en C et non en C++ : il utilise des macros d'initialisation
# du pilote qui ne sont valides qu'en C.
# =============================================================================

idf_component_register(
    SRCS "CompanionScreen.cpp"
         "QrMatrix.cpp"
         "WeatherScene.cpp"
         "display_start.c"
         "lvgl_memory.c"
    INCLUDE_DIRS "include"
    EMBED_FILES "fonts/Inter-400.ttf"
                "fonts/Inter-500.ttf"
                "fonts/Inter-600.ttf"
)

# Les fonctions de lvgl_memory.c ne sont appelées que par LVGL, jamais par ce composant :
# « -u » demande à l'éditeur de liens d'aller les chercher quand même.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u lv_malloc_core")
