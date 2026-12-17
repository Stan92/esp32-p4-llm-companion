# =============================================================================
# main/CMakeLists.txt — Le composant "main" (point d'entrée)
# =============================================================================
# Équivalent d'un .csproj :
#   SRCS          : les fichiers à compiler
#   INCLUDE_DIRS  : où chercher les .h
#   REQUIRES      : les composants dont on dépend (≈ références de projet)
# =============================================================================

idf_component_register(
    SRCS "main.cpp"
         "cache_workaround.c"
    INCLUDE_DIRS "."
    REQUIRES agents llm ui tools vision wifi sensors audio web hal soc nvs_flash esp_app_format
)
