// ============================================================================
// BpeTokenizer.cpp — Texte <-> tokens
// ============================================================================

#include "BpeTokenizer.h"

#include <cstring>
#include <limits>

namespace companion::llm {

    // Fonctions d'aide visibles seulement dans ce fichier (namespace anonyme ≈ "private static").
    namespace {

        // Lit une valeur de type T à la position "offset" puis avance "offset".
        // "template" = générique : T est déduit à l'appel (Read<float>, Read<int32_t>).
        // memcpy : lecture sûre même si l'adresse n'est pas alignée (voir ModelConfig.cpp).
        template <typename T>
        bool Read(const uint8_t* data, size_t size, size_t& offset, T& value)
        {
            if (offset + sizeof(T) > size)
            {
                return false;
            }

            std::memcpy(&value, data + offset, sizeof(T));
            offset += sizeof(T);
            return true;
        }

        // Un token-octet s'écrit "<0xXX>". Renvoie true et l'octet si "piece" en est un.
        bool TryParseByteToken(const std::string& piece, uint8_t& value)
        {
            if (piece.size() != 6 || piece.compare(0, 3, "<0x") != 0 || piece[5] != '>')
            {
                return false;
            }

            int result = 0;
            for (int i = 3; i < 5; i++)
            {
                const char c = piece[i];
                int digit;
                if (c >= '0' && c <= '9') digit = c - '0';
                else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
                else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
                else return false;
                result = result * 16 + digit;
            }

            value = static_cast<uint8_t>(result);
            return true;
        }

        // Nombre d'octets du caractère UTF-8 qui commence par cet octet (1 à 4).
        // En UTF-8, le premier octet annonce la longueur : 0xxxxxxx = 1, 110xxxxx = 2,
        // 1110xxxx = 3, 11110xxx = 4. « é » fait 2 octets, « € » en fait 3.
        size_t Utf8Length(uint8_t first)
        {
            if (first < 0x80) return 1;
            if ((first & 0xE0) == 0xC0) return 2;
            if ((first & 0xF0) == 0xE0) return 3;
            if ((first & 0xF8) == 0xF0) return 4;
            return 1;   // octet invalide : traité seul
        }

    } // namespace

    bool BpeTokenizer::Load(const uint8_t* data, size_t size, int vocabSize)
    {
        vocab_.clear();
        scores_.clear();
        idsByText_.clear();

        size_t offset = 0;
        int32_t maxTokenLength = 0;
        if (data == nullptr || !Read(data, size, offset, maxTokenLength) ||
            maxTokenLength <= 0 || maxTokenLength > 1024)
        {
            return false;   // partition vide (0xFFFFFFFF = -1) ou fichier inattendu
        }

        // reserve : prévoit la place d'un coup, pour éviter des réallocations successives.
        vocab_.reserve(vocabSize);
        scores_.reserve(vocabSize);

        for (int id = 0; id < vocabSize; id++)
        {
            float score = 0.0f;
            int32_t length = 0;
            if (!Read(data, size, offset, score) || !Read(data, size, offset, length) ||
                length < 0 || length > maxTokenLength || offset + length > size)
            {
                vocab_.clear();
                scores_.clear();
                idsByText_.clear();
                return false;
            }

            // Construit une std::string à partir de "length" octets (pas de zéro final dans le fichier).
            // reinterpret_cast : on demande au compilateur de voir ces octets comme des char.
            vocab_.emplace_back(reinterpret_cast<const char*>(data + offset), static_cast<size_t>(length));
            scores_.push_back(score);
            offset += length;

            // emplace n'écrase pas une clé existante : si deux tokens ont le même texte,
            // on garde le premier (comme TryAdd en C#).
            idsByText_.emplace(vocab_.back(), id);
        }

        // Où commencent les tokens-octets dans ce vocabulaire (voir le .h).
        const int firstByteToken = FindToken("<0x00>");
        byteTokenOffset_ = firstByteToken == -1 ? kByteTokenOffset : firstByteToken;

        return true;
    }

    const std::string& BpeTokenizer::TokenText(int token) const
    {
        // "static" : une seule chaîne vide pour tout le programme, qui existe toujours.
        // On peut donc en rendre une référence sans risque.
        static const std::string empty;
        return token >= 0 && token < VocabSize() ? vocab_[token] : empty;
    }

    int BpeTokenizer::FindToken(const std::string& text) const
    {
        // find renvoie un « itérateur » : end() signifie « pas trouvé » ; sinon
        // ->second est la valeur (≈ TryGetValue en C#).
        const auto found = idsByText_.find(text);
        return found == idsByText_.end() ? -1 : found->second;
    }

    std::vector<int> BpeTokenizer::Encode(const std::string& text, bool addBos, bool addEos,
                                          bool addDummyPrefix) const
    {
        std::vector<int> tokens;
        tokens.reserve(text.size() + 3);

        // 1. BOS.
        if (addBos)
        {
            tokens.push_back(kBosToken);
        }

        // 2. Espace factice en tête (convention SentencePiece), sauf pour un morceau.
        if (!text.empty() && addDummyPrefix)
        {
            const int spaceId = FindToken(" ");
            if (spaceId != -1)
            {
                tokens.push_back(spaceId);
            }
        }

        // 3. Un token par caractère. std::string contient des octets : on avance
        //    d'un CARACTÈRE UTF-8 à la fois (1 à 4 octets). C'est le rôle que jouait
        //    EnumerateRunes() en C#.
        size_t position = 0;
        while (position < text.size())
        {
            size_t length = Utf8Length(static_cast<uint8_t>(text[position]));
            if (position + length > text.size())
            {
                length = 1;   // caractère tronqué en fin de texte
            }

            const int id = FindToken(text.substr(position, length));
            if (id != -1)
            {
                tokens.push_back(id);
            }
            else
            {
                // Caractère absent du vocabulaire : un token-octet par octet.
                for (size_t i = 0; i < length; i++)
                {
                    tokens.push_back(static_cast<uint8_t>(text[position + i]) + byteTokenOffset_);
                }
            }

            position += length;
        }

        // 4. Fusions BPE : tant qu'une paire de voisins existe dans le vocabulaire,
        //    fusionner celle qui a le meilleur score.
        std::string merged;
        while (true)
        {
            float bestScore = -std::numeric_limits<float>::infinity();
            int bestId = -1;
            int bestIndex = -1;

            // "+ 1 <" plutôt que "< size() - 1" : size() est non signé, et 0 - 1
            // y vaudrait 4 milliards au lieu de -1. Piège classique du C++.
            for (size_t i = 0; i + 1 < tokens.size(); i++)
            {
                merged = vocab_[tokens[i]];
                merged += vocab_[tokens[i + 1]];
                const int id = FindToken(merged);

                // ">" strict : à score égal, la paire la plus à gauche l'emporte (comme run.c).
                if (id != -1 && scores_[id] > bestScore)
                {
                    bestScore = scores_[id];
                    bestId = id;
                    bestIndex = static_cast<int>(i);
                }
            }

            if (bestIndex == -1)
            {
                break;
            }

            tokens[bestIndex] = bestId;
            tokens.erase(tokens.begin() + bestIndex + 1);   // ≈ RemoveAt(bestIndex + 1)
        }

        // 5. EOS.
        if (addEos)
        {
            tokens.push_back(kEosToken);
        }

        return tokens;
    }

    void BpeTokenizer::AppendToken(int previousToken, int token, std::string& output) const
    {
        if (token < 0 || token >= VocabSize() || token == kBosToken || token == kEosToken)
        {
            return;
        }

        const std::string& piece = vocab_[token];   // "&" : référence, pas de copie

        // Après BOS, l'espace initial du premier mot est retiré.
        const size_t start = (previousToken == kBosToken && !piece.empty() && piece[0] == ' ') ? 1 : 0;

        // Token-octet "<0xXX>" : on ajoute l'octet lui-même.
        uint8_t value = 0;
        if (start == 0 && TryParseByteToken(piece, value))
        {
            output.push_back(static_cast<char>(value));
            return;
        }

        output.append(piece, start, std::string::npos);   // de "start" jusqu'à la fin
    }

    std::string BpeTokenizer::Decode(const std::vector<int>& tokens) const
    {
        std::string text;
        int previous = -1;
        for (const int token : tokens)   // ≈ foreach
        {
            AppendToken(previous, token, text);
            previous = token;
        }

        return text;
    }

} // namespace companion::llm
