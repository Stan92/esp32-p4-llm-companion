// ============================================================================
// ITextGenerator.h — Interface d'un générateur de texte
// ============================================================================
// Même interface que dans le projet d'exercices (Ex02).
// Implémentations prévues :
//   - TemplateGenerator : phrases écrites à la main (module 0)
//   - LlmGenerator      : ton micro-LLM (module 3)
// ============================================================================

#pragma once

#include <string>

namespace companion::agents {

    class ITextGenerator
    {
    public:
        virtual ~ITextGenerator() = default;   // Destructeur virtuel : obligatoire dans une interface

        virtual std::string Generate(const std::string& intent) = 0;
        virtual std::string Name() const = 0;
    };

} // namespace companion::agents
