// ============================================================================
// CaptiveDns.h — Le serveur de noms du réseau créé par la carte
// ============================================================================
// Tant que la carte est un point d'accès Wi-Fi, elle répond à toute question de
// nom par sa propre adresse (voir DnsAnswer.h pour le pourquoi et le format).
// Ce service est la partie « réseau » : une tâche qui attend les questions sur
// le port 53 et renvoie les réponses fabriquées par BuildDnsAnswer.
//
// Comparaison C# : un UdpClient lu en boucle dans une tâche de fond, que l'on
// arrête en levant un drapeau.
// ============================================================================
#pragma once

#include <atomic>
#include <cstdint>

namespace companion::web {

    class CaptiveDns
    {
    public:
        // Lance le serveur. "address" : l'adresse donnée en réponse à toutes les
        // questions, ses quatre octets dans l'ordre de lecture (192, 168, 4, 1).
        // Sans effet s'il tourne déjà. false si le port ne peut pas être ouvert.
        bool Start(const uint8_t address[4]);

        // Demande l'arrêt. La tâche s'en aperçoit en une seconde au plus et se termine.
        void Stop();

        bool Running() const { return running_.load(); }

    private:
        static void Task(void* self);

        std::atomic<bool> running_{false};   // false : la tâche doit s'arrêter
        std::atomic<bool> alive_{false};     // true tant que la tâche existe
        uint8_t address_[4] = {};
    };

} // namespace companion::web
