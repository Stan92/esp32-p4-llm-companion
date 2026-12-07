// ============================================================================
// BpeTokenizer.h — Texte <-> tokens
// ============================================================================
// Traduction de LlmLab.Tokenizer/BpeTokenizer.cs, où chaque étape est expliquée.
// Le tokenizer découpe un texte en morceaux connus du modèle (les tokens), chacun
// désigné par un numéro, et sait refaire le texte à partir des numéros.
//
// Correspondances C# → C++ :
//   string             → std::string (une suite d'OCTETS, ici en UTF-8 ; pas de "char" 16 bits)
//   string[]           → std::vector<std::string>
//   List<int>          → std::vector<int>
//   Dictionary<,>      → std::unordered_map<,>
// ============================================================================

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace companion::llm {

    class BpeTokenizer
    {
    public:
        static constexpr int kUnknownToken = 0;
        static constexpr int kBosToken = 1;        // début de texte
        static constexpr int kEosToken = 2;        // fin de texte
        static constexpr int kByteTokenOffset = 3; // l'octet b est le token b + 3

        // Lit le vocabulaire depuis un bloc de mémoire au format tok512.bin :
        // un entier (longueur maximale d'un token), puis pour chaque token
        // un float (score), un entier (longueur) et les octets du texte.
        // Renvoie false si le bloc est trop court ou incohérent (partition vide).
        bool Load(const uint8_t* data, size_t size, int vocabSize);

        int VocabSize() const { return static_cast<int>(vocab_.size()); }

        // Identifiant du token ayant exactement ce texte, ou -1.
        int FindToken(const std::string& text) const;

        // Texte → tokens (BOS et EOS facultatifs).
        // addDummyPrefix : ajouter l'espace « factice » devant le texte. Vrai pour un texte
        // complet ; faux pour un MORCEAU écrit à la suite d'un texte déjà commencé (module 5 :
        // le résultat d'un outil, placé juste après une balise).
        std::vector<int> Encode(const std::string& text, bool addBos, bool addEos,
                                bool addDummyPrefix = true) const;

        // Texte d'un token (chaîne vide si le numéro est hors du vocabulaire).
        const std::string& TokenText(int token) const;

        // Ajoute à "output" les octets du token, connaissant le token précédent
        // (après BOS, l'espace initial est retiré).
        void AppendToken(int previousToken, int token, std::string& output) const;

        // Tokens → texte.
        std::string Decode(const std::vector<int>& tokens) const;

    private:
        std::vector<std::string> vocab_;                // texte de chaque token
        // Numéro réel du token <0x00> dans CE vocabulaire. C'est 3 dans les vocabulaires de
        // llama2.c, mais les balises <call> et <result> du mode agent se placent juste après
        // les 3 tokens spéciaux et décalent les tokens-octets.
        int byteTokenOffset_ = kByteTokenOffset;
        std::vector<float> scores_;                     // score de chaque token
        std::unordered_map<std::string, int> idsByText_; // dictionnaire inverse
    };

} // namespace companion::llm
