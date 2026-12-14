// ============================================================================
// AgentRuntime.cpp — Traduction C++ de LlmLab.Agent\AgentRuntime.cs
// ============================================================================
#include "AgentRuntime.h"

#include <optional>

#include "AgentFormat.h"
#include "MarkerFormatter.h"

namespace companion::agents {

    using llm::SessionStep;
    using llm::StopReason;

    AgentRuntime::AgentRuntime(llm::LlmEngine& engine, std::span<ITool* const> tools, bool exactArguments)
        : engine_(engine), tools_(tools), grammar_(engine.Tokenizer(), exactArguments)
    {
    }

    ITool* AgentRuntime::FindTool(std::string_view name) const
    {
        for (ITool* tool : tools_)
        {
            if (tool->Name() == name)
            {
                return tool;
            }
        }

        return nullptr;   // outil inconnu
    }

    // -----------------------------------------------------------------------
    // Le brouillon de la phrase
    // -----------------------------------------------------------------------
    // Le moteur donne tout le texte du tour en cours. Deux cas :
    //   - il commence par « < » : c'est un appel d'outil (<call>…), qui ne se montre pas ;
    //   - sinon c'est la phrase finale en train de s'écrire. On en retire ce qui n'est pas
    //     encore montrable (un caractère accentué dont il manque un octet, un marqueur
    //     commencé comme « <TEM »), on remplace les marqueurs complets par leurs valeurs, et
    //     on donne le résultat au lecteur.
    void AgentRuntime::OnStepText(std::string_view text)
    {
        if (phraseListener_ == nullptr || draftInput_ == nullptr)
        {
            return;
        }

        // La phrase commence par une espace (comme à l'entraînement) ; un appel, par « < ».
        if (text.empty() || text.front() != ' ')
        {
            return;
        }
        while (!text.empty() && text.front() == ' ')
        {
            text.remove_prefix(1);
        }

        // Un caractère UTF-8 de plusieurs octets commence par un octet « 11xxxxxx » suivi
        // d'octets « 10xxxxxx ». On recule jusqu'au dernier octet de début : s'il annonce
        // plus d'octets qu'il n'y en a, le caractère est incomplet et on le retire.
        size_t start = text.size();
        while (start > 0 && (static_cast<unsigned char>(text[start - 1]) & 0xC0) == 0x80)
        {
            start--;
        }
        if (start > 0)
        {
            const unsigned char lead = static_cast<unsigned char>(text[start - 1]);
            const size_t expected = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
            if (text.size() - (start - 1) < expected)
            {
                text = text.substr(0, start - 1);
            }
        }

        // Un marqueur commencé et pas encore fermé : on s'arrête juste avant.
        const size_t open = text.rfind('<');
        if (open != std::string_view::npos && text.find('>', open) == std::string_view::npos)
        {
            text = text.substr(0, open);
        }

        if (text.empty())
        {
            return;
        }

        // Un brouillon que le contrôle refuse (chiffre, marqueur inconnu) n'est pas montré :
        // l'écran garde le précédent, et Run décidera à la fin.
        std::optional<std::string> draft = MarkerFormatter::Format(text, *draftInput_, nullptr);
        if (draft && *draft != lastDraft_)
        {
            lastDraft_ = std::move(*draft);
            phraseListener_->OnPhraseDraft(lastDraft_);
        }
    }

    AgentAnswer AgentRuntime::Run(const std::string& request, float temperature, float topP, uint64_t seed)
    {
        AgentAnswer answer;

        // Petite fonction locale (lambda) pour les échecs : elle note la raison et rend la
        // réponse. [&] : elle peut lire et modifier les variables de Run, ici "answer".
        const auto fail = [&](std::string problem) {
            answer.success = false;
            answer.problem = std::move(problem);
            return answer;
        };

        if (!IsValidRequest(request))
        {
            return fail("demande mal formee");
        }

        // "input" réunit peu à peu toutes les valeurs connues : celles de la demande, puis
        // celles des outils. C'est elle qui servira à remplacer les marqueurs de la phrase.
        std::string input = request;
        answer.transcript = request;

        // Le brouillon : le moteur nous préviendra à chaque token tant que cet objet vit.
        // Sa destruction, à n'importe quel « return » de cette fonction, débranche tout :
        // c'est le rôle du destructeur (≈ un « using » en C#, ou un try / finally).
        struct ListenerGuard
        {
            AgentRuntime& runtime;
            ~ListenerGuard()
            {
                runtime.engine_.SetTextListener(nullptr);
                runtime.draftInput_ = nullptr;
            }
        } guard{*this};
        lastDraft_.clear();
        if (phraseListener_ != nullptr)
        {
            draftInput_ = &input;
            engine_.SetTextListener(this);
        }

        // La grammaire n'est branchée que si le vocabulaire a les balises (sinon nullptr).
        if (!engine_.StartSession(request, temperature, topP, seed, grammar_.IsUsable() ? &grammar_ : nullptr))
        {
            return fail("moteur indisponible ou tokenizer sans balises");
        }

        while (true)
        {
            SessionStep step = engine_.SessionGenerate(kMaxTokensPerStep);

            switch (step.reason)
            {
            case StopReason::MaxTokens:
                return fail("reponse coupee : limite de tokens atteinte");
            case StopReason::ContextFull:
                return fail("contexte du modele plein");
            case StopReason::Error:
                return fail("erreur du moteur");
            case StopReason::EndOfText:
            {
                // ---- La phrase finale ------------------------------------------------------
                // Le modèle écrit une espace avant sa phrase (comme à l'entraînement).
                std::string_view phrase = step.text;
                while (!phrase.empty() && phrase.front() == ' ')
                {
                    phrase.remove_prefix(1);   // avance le début de la vue d'un caractère
                }

                if (phrase.empty())
                {
                    return fail("le modele n'a ecrit aucune phrase");
                }

                answer.phrase = phrase;
                answer.transcript += ' ';
                answer.transcript += phrase;

                // Dernier contrôle : les marqueurs sont remplacés par les valeurs, et une phrase
                // douteuse (chiffre inventé, marqueur sans valeur) est refusée.
                std::string problem;
                std::optional<std::string> text = MarkerFormatter::Format(answer.phrase, input, &problem);
                if (!text)
                {
                    return fail("phrase refusee : " + problem);
                }

                answer.success = true;
                answer.text = std::move(*text);
                return answer;
            }
            case StopReason::ResultTag:
                break;   // le modèle demande un outil : la suite est après le switch
            }

            // ---- Le modèle a écrit <call>…<result> ---------------------------------------
            if (answer.toolCalls >= kMaxCalls)
            {
                return fail("trop d'appels d'outils pour une demande");
            }

            // Le texte doit être « <call>nom(argument) », sans rien devant.
            std::string_view written = step.text;
            ToolCall call;
            if (written.substr(0, kCallTag.size()) != kCallTag ||
                !ParseCall(written.substr(kCallTag.size()), call))
            {
                return fail("appel d'outil mal ecrit : " + step.text);
            }

            ITool* tool = FindTool(call.name);
            if (tool == nullptr)
            {
                return fail("outil inconnu : " + std::string(call.name));
            }

            const std::string result = tool->Execute(call.argument);

            // Le résultat va entrer dans le contexte du modèle : on vérifie sa forme AVANT.
            if (!IsValidResult(result))
            {
                return fail("l'outil " + std::string(call.name) + " a rendu un resultat mal forme : " + result);
            }

            answer.toolCalls++;
            answer.calls.push_back({std::string(call.name), std::string(call.argument), result});
            AddResultToInput(input, result);

            // Le journal de l'échange : ce que le modèle a écrit, la balise, le résultat.
            answer.transcript += step.text;
            answer.transcript += kResultTag;
            answer.transcript += result;
            answer.transcript += kResultEnd;

            // Le code écrit le résultat et ferme la balise ; le modèle reprendra à la suite.
            engine_.SessionAppend(result + kResultEnd);
        }
    }

} // namespace companion::agents
