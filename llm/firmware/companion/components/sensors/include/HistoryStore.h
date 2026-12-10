// ============================================================================
// HistoryStore.h — Le journal des mesures, gardé en mémoire flash
// ============================================================================
// EnvironmentHistory garde les mesures en mémoire vive : elles disparaissent à
// chaque redémarrage. HistoryStore les écrit en plus dans la flash, pour les
// retrouver au démarrage suivant et pour pouvoir relire plusieurs semaines de
// mesures depuis le PC.
//
// Principe : un JOURNAL, on n'écrit qu'à la suite.
//
//   La zone est découpée en secteurs de 4 096 octets. Chaque secteur commence par
//   un en-tête de 8 octets, suivi de 292 cases de 14 octets (une mesure par case).
//
//     secteur 0            secteur 1            secteur 2
//     [en-tête n° 7][...]  [en-tête n° 8][...]  [en-tête n° 6][...]
//                           ^ secteur courant    ^ le plus ancien : le prochain effacé
//
//   - On remplit les cases du secteur courant l'une après l'autre.
//   - Quand il est plein, on passe au secteur suivant (après le dernier, on revient
//     au premier) : on l'efface, puis on y écrit un en-tête portant un numéro
//     d'ordre augmenté de 1. Les mesures les plus anciennes disparaissent ainsi
//     secteur par secteur.
//   - Au démarrage, le secteur courant est celui dont le numéro d'ordre est le plus
//     grand ; la prochaine case libre est celle qui suit la dernière case écrite.
//
// Pourquoi pas un simple fichier réécrit à chaque mesure ? Parce qu'une flash
// s'efface par secteurs entiers et s'use à chaque effacement (voir
// IHistoryStorage.h). Ici, un secteur n'est effacé qu'une fois toutes les 292
// mesures, soit une fois par jour environ : l'usure est négligeable.
//
// Coupure de courant : chaque mesure porte une somme de contrôle. Une case à moitié
// écrite est reconnue comme abîmée et simplement ignorée à la lecture.
//
// Format d'une case (14 octets, entiers « petit-boutistes » : octet de poids faible
// en premier). L'outil tools/historique.py, côté PC, lit le même format : toute
// modification se fait des deux côtés.
//
//     octets 0 à 3   date de la mesure, en secondes depuis le 1er janvier 1970 (UTC) ;
//                    0 = heure inconnue (carte sans Wi-Fi)
//     octets 4 et 5  température, en dixièmes de degré
//     octets 6 et 7  humidité, en pour cent
//     octets 8 et 9  mesure de gaz, en centaines d'ohms (0 = absente)
//     octets 10, 11  pression, en dixièmes d'hectopascal (0 = absente)
//     octets 12, 13  somme de contrôle des douze octets précédents
//
// Format de l'en-tête d'un secteur (8 octets) : la signature « HIS2 », puis le
// numéro d'ordre sur 4 octets.
//
// Le chiffre de la signature est celui du format. Un secteur écrit dans un format
// plus ancien porte une autre signature : il n'est pas reconnu, donc jamais relu de
// travers. La zone est alors traitée comme vierge, et ces vieux secteurs sont
// effacés un à un à mesure que le journal avance.
//
// Classe sans matériel : elle ne connaît que l'interface IHistoryStorage.
// ============================================================================
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "EnvironmentHistory.h"   // HistorySample
#include "IHistoryStorage.h"

namespace companion::sensors {

    class HistoryStore
    {
    public:
        static constexpr size_t kSectorSize = 4096;   // la taille d'un secteur de la flash
        static constexpr size_t kHeaderSize = 8;      // l'en-tête d'un secteur
        static constexpr size_t kRecordSize = 14;     // une mesure
        static constexpr int kRecordsPerSector = static_cast<int>((kSectorSize - kHeaderSize) / kRecordSize);   // 292

        // "storage" doit vivre aussi longtemps que le journal (on garde une référence).
        explicit HistoryStore(IHistoryStorage& storage) : storage_(storage) {}

        // Retrouve la fin du journal (ou le crée si la zone est vierge). À appeler une
        // fois, avant tout le reste. false : zone introuvable, trop petite ou illisible.
        bool Open();

        // Ajoute une mesure à la suite. false si l'écriture a échoué ou si Open() n'a
        // pas réussi.
        bool Append(const HistorySample& sample);

        // Recopie dans "destination" les mesures les plus récentes, dans l'ordre du
        // temps (la plus ancienne en premier), autant que le tableau peut en tenir.
        // Renvoie le nombre de mesures recopiées.
        int ReadLast(std::span<HistorySample> destination);

        // Le nombre de mesures que la zone peut contenir (0 avant Open()). Le journal
        // n'est jamais « plein » : arrivé au bout, il efface son secteur le plus ancien.
        int Capacity() const { return sectorCount_ * kRecordsPerSector; }

    private:
        // Efface le secteur et y écrit un en-tête : il devient le secteur courant.
        bool StartSector(int sector, uint32_t sequence);

        // Lit l'en-tête d'un secteur. false s'il ne porte pas la signature.
        bool ReadHeader(int sector, uint32_t& sequence);

        // La position, en octets, de la case "slot" du secteur "sector".
        static size_t SlotOffset(int sector, int slot)
        {
            return static_cast<size_t>(sector) * kSectorSize + kHeaderSize + static_cast<size_t>(slot) * kRecordSize;
        }

        IHistoryStorage& storage_;
        bool open_ = false;
        int sectorCount_ = 0;     // nombre de secteurs de la zone
        int current_ = 0;         // le secteur courant
        uint32_t sequence_ = 0;   // son numéro d'ordre
        int nextSlot_ = 0;        // la prochaine case libre (kRecordsPerSector = secteur plein)
    };

} // namespace companion::sensors
