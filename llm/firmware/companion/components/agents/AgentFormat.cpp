// ============================================================================
// AgentFormat.cpp — Lecture des appels et contrôle des résultats d'outils
// ============================================================================
#include "AgentFormat.h"

namespace companion::agents {

    namespace {

        // Les caractères qui servent de séparateurs dans le format : aucun nom ni aucune
        // valeur ne doit en contenir (même liste que ExampleFormat.EnsureSafe en C#).
        bool IsReserved(char c)
        {
            return c == '<' || c == '>' || c == ';' || c == '=' || c == ' ' ||
                   c == '\t' || c == '\r' || c == '\n';
        }

        // true si "text" est une suite "champ=valeur;champ=valeur" bien formée et non vide.
        bool IsFieldList(std::string_view text)
        {
            if (text.empty())
            {
                return false;
            }

            while (true)
            {
                // Un morceau jusqu'au prochain « ; » (ou jusqu'à la fin).
                const size_t separator = text.find(';');
                const std::string_view part = text.substr(0, separator);

                const size_t equals = part.find('=');
                if (equals == std::string_view::npos || equals == 0 || equals == part.size() - 1)
                {
                    return false;   // pas de « = », pas de nom, ou pas de valeur
                }

                // Ni le nom ni la valeur ne contiennent de caractère réservé.
                for (size_t i = 0; i < part.size(); i++)
                {
                    if (i != equals && IsReserved(part[i]))
                    {
                        return false;
                    }
                }

                if (separator == std::string_view::npos)
                {
                    return true;
                }

                text = text.substr(separator + 1);
            }
        }

    } // namespace

    bool ParseCall(std::string_view text, ToolCall& call)
    {
        const size_t open = text.find('(');
        if (open == std::string_view::npos || open == 0 || text.back() != ')')
        {
            return false;
        }

        call.name = text.substr(0, open);
        // substr(début, longueur) : ce qui se trouve entre « ( » et le « ) » final.
        call.argument = text.substr(open + 1, text.size() - open - 2);
        return true;
    }

    bool IsValidResult(std::string_view result)
    {
        return result == kOkResult || IsFieldList(result);
    }

    bool IsValidRequest(std::string_view request)
    {
        constexpr std::string_view prefix = "<intent=";
        if (request.size() < prefix.size() + 2 || request.substr(0, prefix.size()) != prefix ||
            request.back() != '>')
        {
            return false;
        }

        // Entre « <intent= » et « > » : le nom de l'intention, puis éventuellement des champs.
        const std::string_view body = request.substr(prefix.size(), request.size() - prefix.size() - 1);
        const size_t separator = body.find(';');
        const std::string_view intent = body.substr(0, separator);
        if (intent.empty())
        {
            return false;
        }

        for (char c : intent)
        {
            if (IsReserved(c))
            {
                return false;
            }
        }

        return separator == std::string_view::npos || IsFieldList(body.substr(separator + 1));
    }

    std::string_view FindRequestValue(std::string_view request, std::string_view field)
    {
        // On cherche « ;champ= » : le « ; » devant évite de confondre « min » avec la fin
        // d'un autre nom (par exemple un champ « temp_min »).
        size_t position = 0;
        while ((position = request.find(';', position)) != std::string_view::npos)
        {
            const std::string_view rest = request.substr(position + 1);
            if (rest.size() > field.size() && rest.substr(0, field.size()) == field &&
                rest[field.size()] == '=')
            {
                const std::string_view value = rest.substr(field.size() + 1);
                // La valeur s'arrête au « ; » suivant ou au « > » final.
                return value.substr(0, value.find_first_of(";>"));
            }

            position++;
        }

        return {};   // vue vide : champ absent
    }

    void AddResultToInput(std::string& input, std::string_view result)
    {
        if (result == kOkResult || input.empty() || input.back() != '>')
        {
            return;
        }

        input.pop_back();        // retire le « > » final
        input += ';';
        input += result;
        input += '>';
    }

} // namespace companion::agents
