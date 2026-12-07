# =============================================================================
# components/agents/CMakeLists.txt — Le composant "agents"
# =============================================================================
# Un composant ESP-IDF ≈ un projet de bibliothèque dans une solution .NET.
# INCLUDE_DIRS "include" : les .h de ce dossier sont visibles par les composants
# qui déclarent "REQUIRES agents" (ici : main).
# =============================================================================

idf_component_register(
    SRCS "TemplateGenerator.cpp"
         "MarkerFormatter.cpp"
         "AgentFormat.cpp"
         "CallGrammar.cpp"
         "AgentRuntime.cpp"
    INCLUDE_DIRS "include"
    # Module 5 : l'orchestrateur et la grammaire s'appuient sur le moteur (session, tokenizer).
    REQUIRES llm
)
