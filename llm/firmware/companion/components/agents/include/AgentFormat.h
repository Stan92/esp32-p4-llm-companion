// ============================================================================
// AgentFormat.h — Le format d'un échange entre le modèle et ses outils
// ============================================================================
// Traduction (partielle) de AgentFormat.cs : la carte n'a besoin que de LIRE ce
// que le modèle écrit et de vérifier ce que les outils rendent.
//
// Une ligne complète, écrite à tour de rôle par le code et par le modèle :
//
//   <intent=sortie><call>get_weather()<result>meteo=pluie;temp_ext=9> Il pleut…
//   └── code ────┘└────── modèle ───────────┘└──────── code ───────┘└─ modèle ─
// ============================================================================
#pragma once

#include <string>
#include <string_view>

namespace companion::agents {

    // Les deux balises. Chacune est UN SEUL token du vocabulaire.
    inline constexpr std::string_view kCallTag = "<call>";       // écrite par le modèle : « j'appelle un outil »
    inline constexpr std::string_view kResultTag = "<result>";   // écrite par le modèle : « à toi, le code »
    inline constexpr char kResultEnd = '>';                      // écrit par le code : fin du résultat
    inline constexpr std::string_view kOkResult = "ok";          // résultat d'un outil qui n'a rien à rendre

    // Un appel d'outil lu dans le texte du modèle. Des vues sur ce texte : rien n'est copié,
    // elles ne sont donc valables que tant que le texte d'origine existe.
    struct ToolCall
    {
        std::string_view name;       // "start_timer"
        std::string_view argument;   // "25", ou vide
    };

    // Lit "start_timer(25)" → {start_timer, 25}. Renvoie false si le texte n'a pas cette forme.
    bool ParseCall(std::string_view text, ToolCall& call);

    // true si "result" a la forme attendue d'un résultat d'outil : "ok", ou une suite
    // "champ=valeur;champ=valeur" sans caractère réservé. Ce texte va entrer dans le contexte
    // du modèle : on le vérifie AVANT.
    bool IsValidResult(std::string_view result);

    // Cherche la valeur d'un champ dans une demande : dans "<intent=timer;min=25>", le champ
    // "min" vaut "25". Renvoie une vue vide si le champ est absent.
    std::string_view FindRequestValue(std::string_view request, std::string_view field);

    // true si "request" a la forme "<intent=nom>" ou "<intent=nom;champ=valeur;…>".
    bool IsValidRequest(std::string_view request);

    // Ajoute les champs d'un résultat à une entrée : "<intent=sortie>" + "meteo=pluie;temp_ext=9"
    // donne "<intent=sortie;meteo=pluie;temp_ext=9>". Un résultat "ok" ne change rien.
    // L'entrée obtenue réunit TOUTES les valeurs connues : c'est elle que reçoit
    // MarkerFormatter pour remplacer les marqueurs de la phrase.
    void AddResultToInput(std::string& input, std::string_view result);

} // namespace companion::agents
