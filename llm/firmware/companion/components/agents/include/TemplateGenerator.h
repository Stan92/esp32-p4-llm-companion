// ============================================================================
// TemplateGenerator.h — Générateur de phrases par gabarits
// ============================================================================

#pragma once

#include <string>
#include <unordered_map>

#include "ITextGenerator.h"

namespace companion::agents {

    class TemplateGenerator : public ITextGenerator
    {
    public:
        TemplateGenerator();

        std::string Generate(const std::string& intent) override;
        std::string Name() const override;

    private:
        std::unordered_map<std::string, std::string> reponses_;
    };

} // namespace companion::agents
