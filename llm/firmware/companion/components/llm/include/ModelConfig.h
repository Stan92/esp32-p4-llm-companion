// ============================================================================
// ModelConfig.h — L'en-tête du fichier modèle (les 7 entiers du début)
// ============================================================================
// Traduction de LlmLab.Inference/ModelConfig.cs.
//
// Différences avec le C# :
//   - "struct" au lieu de "record" : en C++, struct et class sont la même chose,
//     à ceci près que tout est public par défaut dans une struct.
//   - Pas d'exception : dans un firmware ESP-IDF elles sont désactivées (elles
//     grossissent le programme). Une fonction qui peut échouer renvoie "bool"
//     et remplit un paramètre de sortie, comme int.TryParse en C#.
// ============================================================================

#pragma once   // Ce fichier ne sera inclus qu'une fois par unité de compilation

#include <cstddef>   // size_t
#include <cstdint>   // uint8_t, int32_t : entiers de taille garantie

namespace companion::llm {

    struct ModelConfig
    {
        int dim = 0;              // Taille des vecteurs internes
        int hiddenDim = 0;        // Taille de la couche cachée du MLP
        int layerCount = 0;       // Nombre de couches
        int headCount = 0;        // Nombre de têtes d'attention (requêtes)
        int kvHeadCount = 0;      // Nombre de têtes clé/valeur (GQA)
        int vocabSize = 0;        // Nombre de tokens du vocabulaire
        int seqLen = 0;           // Longueur maximale du contexte
        bool sharedClassifier = true;   // Le classifier réutilise la table d'embeddings

        // Taille de l'en-tête dans le fichier : 7 entiers de 4 octets.
        static constexpr size_t kHeaderSizeInBytes = 7 * sizeof(int32_t);

        // "const" après la parenthèse : la méthode ne modifie pas l'objet
        // (≈ une propriété en lecture seule en C#).
        int HeadSize() const { return dim / headCount; }
        int KvDim() const { return kvHeadCount * HeadSize(); }

        // Nombre de float attendus après l'en-tête (même calcul qu'en C#).
        size_t ExpectedWeightCount() const;

        // Lit et vérifie l'en-tête au début d'un bloc de mémoire.
        //   data, size : le bloc (ici, la partition projetée en mémoire)
        //   out        : rempli si la lecture réussit ("&" = passage par référence, ≈ "out" en C#)
        // Renvoie false si le bloc est trop petit ou si les valeurs sont incohérentes
        // (cas typique : partition vide, jamais flashée, remplie de 0xFF).
        static bool Read(const uint8_t* data, size_t size, ModelConfig& out);
    };

} // namespace companion::llm
