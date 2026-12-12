// ============================================================================
// MessageQueue.cpp — La file des messages reçus, en attente d'être lus
// ============================================================================
#include "MessageQueue.h"

namespace companion::tools {

    namespace {

        constexpr char kFieldSeparator = '\x1F';
        constexpr char kLineSeparator = '\n';

        // Un champ ne doit contenir aucun des deux séparateurs : on les remplace par une
        // espace avant d'écrire. (L'appelant retire déjà ces caractères : c'est une sécurité.)
        std::string Clean(const std::string& field)
        {
            std::string clean = field;
            for (char& c : clean)
            {
                if (c == kFieldSeparator || c == kLineSeparator)
                {
                    c = ' ';
                }
            }

            return clean;
        }
    }

    AddResult MessageQueue::Add(const Message& message)
    {
        // Une annonce prend la place de l'annonce non lue, s'il y en a une.
        if (message.kind != MessageKind::Note)
        {
            for (Message& waiting : messages_)
            {
                if (waiting.kind != MessageKind::Note)
                {
                    waiting = message;
                    version_++;
                    return AddResult::Replaced;
                }
            }
        }

        if (Count() >= kCapacity)
        {
            return AddResult::Full;
        }

        messages_.push_back(message);
        version_++;
        return AddResult::Added;
    }

    void MessageQueue::Dismiss()
    {
        if (messages_.empty())
        {
            return;
        }

        messages_.erase(messages_.begin());
        version_++;
    }

    std::string MessageQueue::Serialize() const
    {
        std::string text;
        for (const Message& message : messages_)
        {
            text += static_cast<char>('0' + static_cast<int>(message.kind));
            text += kFieldSeparator;
            text += Clean(message.time);
            text += kFieldSeparator;
            text += Clean(message.text);
            text += kFieldSeparator;
            text += Clean(message.detail);
            text += kFieldSeparator;
            text += Clean(message.drawing);
            text += kLineSeparator;
        }

        return text;
    }

    void MessageQueue::Deserialize(std::string_view text)
    {
        messages_.clear();
        version_++;

        size_t start = 0;
        while (start < text.size() && Count() < kCapacity)
        {
            size_t end = text.find(kLineSeparator, start);
            if (end == std::string_view::npos)
            {
                end = text.size();
            }

            const std::string_view line = text.substr(start, end - start);
            start = end + 1;

            // Les champs : sorte, heure, texte, précision, puis le dessin s'il y en a un.
            // Une ligne qui n'a pas cette forme (mémoire abîmée) est ignorée.
            const size_t first = line.find(kFieldSeparator);
            const size_t second = first == std::string_view::npos ? first : line.find(kFieldSeparator, first + 1);
            const size_t third = second == std::string_view::npos ? second : line.find(kFieldSeparator, second + 1);
            if (third == std::string_view::npos || first != 1 || line[0] < '0' || line[0] > '3')
            {
                continue;
            }

            Message message;
            message.kind = static_cast<MessageKind>(line[0] - '0');
            message.time = std::string(line.substr(first + 1, second - first - 1));
            message.text = std::string(line.substr(second + 1, third - second - 1));
            const size_t fourth = line.find(kFieldSeparator, third + 1);
            message.detail = std::string(line.substr(third + 1, fourth == std::string_view::npos ? fourth : fourth - third - 1));
            if (fourth != std::string_view::npos)
            {
                message.drawing = std::string(line.substr(fourth + 1));
            }

            // Un message sans texte n'a de sens que s'il porte un dessin.
            if (!message.text.empty() || !message.drawing.empty())
            {
                messages_.push_back(message);
            }
        }
    }

} // namespace companion::tools
