// ============================================================================
// IHistoryStorage.h — Une zone de mémoire flash, vue par le journal des mesures
// ============================================================================
// Le journal des mesures (HistoryStore) ne parle pas directement à la flash : il
// passe par cette interface. Deux réalisations existent :
//   - PartitionStorage : la vraie partition de la carte ;
//   - une fausse flash en mémoire vive, dans le programme d'essai qui tourne sur PC.
// C'est ce qui permet d'essayer le journal (zone pleine, coupure de courant…) sans
// carte. Comparaison C# : une interface IStorage injectée par le constructeur, avec
// une implémentation « en mémoire » pour les tests unitaires.
//
// Une mémoire flash ne se comporte pas comme un disque :
//   - EFFACER met tous les bits à 1 (chaque octet vaut 0xFF), et ne se fait que par
//     blocs entiers, les « secteurs » de 4 096 octets ;
//   - ÉCRIRE ne peut que passer des bits de 1 à 0. Pour réécrire un octet déjà
//     écrit, il faut donc effacer tout son secteur ;
//   - chaque secteur supporte environ 100 000 effacements.
// ============================================================================
#pragma once

#include <cstddef>

namespace companion::sensors {

    class IHistoryStorage
    {
    public:
        virtual ~IHistoryStorage() = default;

        // La taille de la zone, en octets (0 si elle est introuvable).
        virtual size_t Size() const = 0;

        // Lit "length" octets à partir de "offset" (0 = début de la zone).
        virtual bool Read(size_t offset, void* destination, size_t length) = 0;

        // Écrit "length" octets à partir de "offset". La zone visée doit être effacée.
        virtual bool Write(size_t offset, const void* source, size_t length) = 0;

        // Efface "length" octets à partir de "offset" ; les deux sont des multiples
        // de la taille d'un secteur.
        virtual bool Erase(size_t offset, size_t length) = 0;
    };

} // namespace companion::sensors
