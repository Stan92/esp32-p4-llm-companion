# =============================================================================
# CMakeLists.txt racine du projet ESP-IDF « companion »
# =============================================================================
# Équivalent du fichier .slnx : il déclare le projet. ESP-IDF trouve tout seul
# le dossier "main" et les dossiers de "components".
# Ces trois lignes sont toujours les mêmes pour un projet ESP-IDF.
# =============================================================================

cmake_minimum_required(VERSION 3.16)

# Version du programme, montrée par Kiwibi : trois nombres, augmentés à chaque version publiée
# (le dernier pour une correction, celui du milieu pour une nouveauté).
set(PROJECT_VER "1.1.0")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(companion)
