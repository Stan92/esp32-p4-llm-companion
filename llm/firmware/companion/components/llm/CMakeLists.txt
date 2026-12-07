# =============================================================================
# components/llm/CMakeLists.txt — Le composant "llm" (module 3)
# =============================================================================
# Le moteur d'inférence : la traduction en C++ des projets LlmLab.Inference et
# LlmLab.Tokenizer du module 1.
#
# REQUIRES : les composants d'ESP-IDF dont on dépend.
#   esp_partition : trouver une partition de la flash et la projeter en mémoire
#   esp_timer     : esp_timer_get_time(), le chronomètre en microsecondes
# (heap_caps_malloc et FreeRTOS font partie des composants toujours disponibles.)
# =============================================================================

idf_component_register(
    SRCS "ModelConfig.cpp"
         "ModelStorage.cpp"
         "MathOps.cpp"
         "TransformerWeights.cpp"
         "Transformer.cpp"
         "QuantizedOps.cpp"
         "GroupDotsPie.S"
         "ParallelRunner.cpp"
         "QuantizedTransformer.cpp"
         "BpeTokenizer.cpp"
         "Sampler.cpp"
         "LlmEngine.cpp"
    INCLUDE_DIRS "include"
    REQUIRES esp_partition esp_timer
)

# -ffp-contract=off : interdit au compilateur de fusionner « a * b + c » en une seule
# instruction (FMA, fused multiply-add). Cette fusion arrondit une seule fois au lieu de
# deux : les résultats différeraient légèrement de ceux du C#, qui ne fusionne pas.
# Mesuré à l'étape 6 du module 3 : l'autoriser ne fait rien gagner avec deux cœurs
# (311 ms par réponse contre 312) et 4 % avec un seul. On garde donc l'exactitude.
target_compile_options(${COMPONENT_LIB} PRIVATE -ffp-contract=off)
