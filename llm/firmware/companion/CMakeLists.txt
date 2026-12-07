# =============================================================================
# CMakeLists.txt racine du projet ESP-IDF « companion »
# =============================================================================
# Équivalent du fichier .slnx : il déclare le projet. ESP-IDF trouve tout seul
# le dossier "main" et les dossiers de "components".
# Ces trois lignes sont toujours les mêmes pour un projet ESP-IDF.
# =============================================================================

cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

project(companion)
