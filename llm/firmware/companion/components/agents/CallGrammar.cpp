// ============================================================================
// CallGrammar.cpp — Traduction C++ de LlmLab.Agent\CallGrammar.cs
// ============================================================================
// Les méthodes sont dans le même ordre et portent les mêmes noms qu'en C#.
// ============================================================================
#include "CallGrammar.h"

#include <limits>   // std::numeric_limits : les valeurs extrêmes d'un type

#include "AgentFormat.h"

namespace companion::agents {

    namespace {

        // « Moins l'infini » pour un float (≈ float.NegativeInfinity en C#).
        constexpr float kMinusInfinity = -std::numeric_limits<float>::infinity();

        bool IsAsciiDigit(char c) { return c >= '0' && c <= '9'; }

        // true si "text" commence par "prefix" (≈ StartsWith).
        bool StartsWith(std::string_view text, std::string_view prefix)
        {
            return text.size() >= prefix.size() && text.substr(0, prefix.size()) == prefix;
        }

    } // namespace

    CallGrammar::CallGrammar(const llm::BpeTokenizer& tokenizer, bool exactArguments)
        // Liste d'initialisation : les membres sont construits ici, avant le corps du
        // constructeur. Obligatoire pour une référence (tokenizer_), qui ne peut pas être
        // « vide » puis remplie plus tard.
        : tokenizer_(tokenizer),
          exactArguments_(exactArguments),
          callTagId_(tokenizer.FindToken(std::string(kCallTag))),
          resultTagId_(tokenizer.FindToken(std::string(kResultTag)))
    {
    }

    void CallGrammar::Reset(const std::string& request)
    {
        inCall_ = false;
        written_.clear();
        request_ = request;
    }

    void CallGrammar::Accept(int token)
    {
        if (token == callTagId_)
        {
            inCall_ = true;
            written_.clear();
        }
        else if (token == resultTagId_)
        {
            inCall_ = false;
        }
        else if (inCall_)
        {
            written_ += tokenizer_.TokenText(token);
        }
    }

    void CallGrammar::Apply(std::span<float> logits)
    {
        if (!IsUsable())
        {
            return;
        }

        if (!inCall_)
        {
            // Hors d'un appel, le modèle écrit librement. Une seule interdiction : la balise
            // <result> sans appel devant elle, qui tromperait l'orchestrateur.
            logits[resultTagId_] = kMinusInfinity;
            return;
        }

        // L'appel est complet : la seule suite possible est <result>.
        if (IsCompleteCall(written_))
        {
            for (size_t id = 0; id < logits.size(); id++)
            {
                if (static_cast<int>(id) != resultTagId_)
                {
                    logits[id] = kMinusInfinity;
                }
            }

            return;
        }

        // Sinon : ne garder que les tokens dont le texte, ajouté à ce qui est écrit, reste le
        // DÉBUT d'un appel valide. 512 comparaisons de quelques caractères : négligeable devant
        // un appel au modèle.
        for (size_t id = 0; id < logits.size(); id++)
        {
            const std::string& text = tokenizer_.TokenText(static_cast<int>(id));
            bool allowed = false;
            if (!text.empty())
            {
                // candidate_ est réutilisé : assign + append ne réallouent pas une fois la
                // taille atteinte, contrairement à « written_ + text » qui créerait une chaîne.
                candidate_.assign(written_);
                candidate_.append(text);
                allowed = IsCallPrefix(candidate_);
            }

            if (!allowed)
            {
                logits[id] = kMinusInfinity;
            }
        }
    }

    bool CallGrammar::IsCompleteCall(std::string_view text) const
    {
        return !text.empty() && text.back() == ')' && IsCallPrefix(text);
    }

    bool CallGrammar::IsCallPrefix(std::string_view text) const
    {
        for (const ToolSpec& tool : kTools)
        {
            const size_t nameLength = tool.name.size();

            // On compare "text" à « nom( » sans fabriquer cette chaîne : d'abord le nom,
            // puis la parenthèse.
            if (text.size() <= nameLength)
            {
                // Texte plus court que le nom (ou égal) : il doit en être le début.
                if (StartsWith(tool.name, text))
                {
                    return true;
                }

                continue;
            }

            // Texte plus long que le nom : il doit commencer par « nom( ».
            if (!StartsWith(text, tool.name) || text[nameLength] != '(')
            {
                continue;
            }

            // Ce qui suit « nom( ».
            const std::string_view rest = text.substr(nameLength + 1);

            // Outil sans argument : rien, ou la parenthèse fermante seule.
            if (tool.argumentField.empty())
            {
                if (rest.empty() || rest == ")")
                {
                    return true;
                }

                continue;
            }

            // Outil avec argument. Juste « nom( » : c'est encore un début valide, quelle que
            // soit la suite (même règle que le C#, où « nom( » est accepté avant tout contrôle).
            if (rest.empty())
            {
                return true;
            }

            // Puis des chiffres, et éventuellement « ) ».
            const bool closed = !rest.empty() && rest.back() == ')';
            const std::string_view digits = closed ? rest.substr(0, rest.size() - 1) : rest;
            if (IsValidArgument(tool, digits, closed))
            {
                return true;
            }
        }

        return false;
    }

    bool CallGrammar::IsValidArgument(const ToolSpec& tool, std::string_view digits, bool closed) const
    {
        if (digits.size() > static_cast<size_t>(kMaxArgumentDigits))
        {
            return false;
        }

        for (char c : digits)
        {
            if (!IsAsciiDigit(c))
            {
                return false;
            }
        }

        // Une parenthèse fermée sur rien : « start_timer() » n'est pas valide.
        if (closed && digits.empty())
        {
            return false;
        }

        if (!exactArguments_)
        {
            return true;
        }

        // Mode exact : les chiffres doivent être le début (ou, parenthèse fermée, la totalité)
        // de la valeur donnée dans la demande.
        const std::string_view expected = FindRequestValue(request_, tool.argumentField);
        if (expected.empty())
        {
            return false;   // la demande ne donne pas cette valeur : cet outil ne peut pas être appelé
        }

        return closed ? digits == expected : StartsWith(expected, digits);
    }

} // namespace companion::agents
