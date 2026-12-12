# =============================================================================
# components/tools/CMakeLists.txt — Le composant "tools"
# =============================================================================
# Les VRAIS outils de l'agent et les services sur lesquels ils s'appuient :
#   PomodoroService  : le Pomodoro (il compte le temps avec l'horloge de la carte)
#   AlarmClock       : le réveil (logique pure)
#   MessageQueue     : la file des messages reçus par la page web (logique pure)
#   RealTools.h      : start_pomodoro et stop_pomodoro, fines enveloppes autour du service
#   WeatherTool.h, EnvironmentTool.h, ForecastTools.h : les outils de la météo, du capteur
#                      et des prévisions (tout leur code est dans le .h)
#
# REQUIRES :
#   agents    : l'interface ITool
#   wifi      : WeatherService, sur lequel s'appuie l'outil get_weather (WeatherTool.h)
#   sensors   : EnvironmentService, sur lequel s'appuie read_environment (EnvironmentTool.h)
#   esp_timer : esp_timer_get_time(), l'horloge en microsecondes
# =============================================================================

idf_component_register(
    SRCS "PomodoroService.cpp"
         "AlarmClock.cpp"
         "MessageQueue.cpp"
         "Drawing.cpp"
    INCLUDE_DIRS "include"
    REQUIRES agents wifi sensors esp_timer
)
