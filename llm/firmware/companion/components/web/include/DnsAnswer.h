// ============================================================================
// DnsAnswer.h — Répondre « c'est moi » à toute question de nom
// ============================================================================
// Quand un navigateur veut ouvrir « exemple.com », il demande d'abord à un
// serveur de noms (DNS) l'adresse de la machine qui porte ce nom. La question et
// la réponse sont de petits paquets d'octets au format fixé depuis 1987.
//
// Quand la carte crée son propre réseau Wi-Fi, il n'y a pas d'Internet derrière.
// Elle se déclare alors serveur de noms de ce réseau et répond à TOUTE question
// par sa propre adresse. Le téléphone qui vient de rejoindre le réseau teste
// l'accès à Internet en ouvrant une adresse connue ; il tombe sur la carte,
// comprend qu'il faut « passer par une page d'accueil » et l'ouvre de lui-même.
// C'est le mécanisme des réseaux Wi-Fi d'hôtel (« portail captif »).
//
// Cette fonction fabrique la réponse à partir de la question, sur place. Elle ne
// touche à aucun matériel : elle s'essaie sur PC (host_test/DnsAnswerTest.cpp).
//
// Format d'un paquet (les nombres de 16 bits ont l'octet de poids fort en premier) :
//
//     octets 0, 1    identifiant choisi par celui qui questionne, recopié dans la réponse
//     octets 2, 3    drapeaux : question ou réponse, type d'opération, code d'erreur
//     octets 4, 5    nombre de questions (toujours 1 en pratique)
//     octets 6, 7    nombre de réponses
//     octets 8 à 11  deux autres compteurs, que nous laissons à zéro
//     ensuite        la question : le nom, découpé en morceaux précédés de leur
//                    longueur (3 www 7 exemple 3 com 0), puis le type demandé
//                    (1 = adresse IPv4) et la classe (1 = Internet), sur 2 octets chacun
//     ensuite        les réponses
// ============================================================================
#pragma once

#include <cstddef>
#include <cstdint>

namespace companion::web {

    // La place qu'ajoute une réponse à la suite de la question : 16 octets.
    inline constexpr size_t kDnsAnswerSize = 16;

    // Transforme la question contenue dans "packet" (longueur "length") en sa réponse,
    // dans le même tableau, et rend la longueur de la réponse. 0 : le paquet n'est pas
    // une question ordinaire, il ne faut rien répondre.
    //   capacity : la taille du tableau ; la réponse est plus longue que la question
    //              de kDnsAnswerSize octets au plus ;
    //   address  : l'adresse IPv4 donnée en réponse, ses quatre octets dans l'ordre
    //              où on les lit (192, 168, 4, 1).
    // Une question qui demande autre chose qu'une adresse IPv4 (une adresse IPv6, par
    // exemple) reçoit une réponse vide, sans erreur : le téléphone se rabat sur l'IPv4.
    inline size_t BuildDnsAnswer(uint8_t* packet, size_t length, size_t capacity, const uint8_t address[4])
    {
        constexpr size_t kHeaderSize = 12;
        if (length < kHeaderSize + 5)   // l'en-tête, un nom vide (1 octet), type et classe
        {
            return 0;
        }

        // Octet 2 : le bit de poids fort dit « ceci est une réponse » ; les quatre bits
        // suivants donnent l'opération (0 = question ordinaire).
        const bool isResponse = (packet[2] & 0x80) != 0;
        const int operation = (packet[2] >> 3) & 0x0F;
        const int questions = (packet[4] << 8) | packet[5];
        if (isResponse || operation != 0 || questions != 1)
        {
            return 0;
        }

        // Parcourir le nom : chaque morceau est précédé de sa longueur, un zéro termine.
        // Une longueur de 64 ou plus n'est pas une longueur mais un renvoi vers un autre
        // endroit du paquet, qui n'a rien à faire dans une question : on refuse.
        size_t position = kHeaderSize;
        while (true)
        {
            if (position >= length)
            {
                return 0;   // nom coupé
            }

            const uint8_t labelLength = packet[position];
            if (labelLength == 0)
            {
                position++;
                break;
            }

            if (labelLength >= 64)
            {
                return 0;
            }

            position += 1 + static_cast<size_t>(labelLength);
        }

        // Après le nom : le type demandé et la classe.
        if (position + 4 > length)
        {
            return 0;
        }

        const int type = (packet[position] << 8) | packet[position + 1];
        const int klass = (packet[position + 2] << 8) | packet[position + 3];
        const size_t questionEnd = position + 4;
        const bool wantsAddress = type == 1 && klass == 1;
        if (wantsAddress && questionEnd + kDnsAnswerSize > capacity)
        {
            return 0;
        }

        // L'en-tête de la réponse. On garde l'identifiant et le bit « réponds-moi en
        // cherchant jusqu'au bout » (bit de poids faible de l'octet 2) ; on lève « ceci
        // est une réponse » (0x80) et « je fais autorité » (0x04). Octet 3 : « je sais
        // chercher jusqu'au bout » (0x80), code d'erreur 0.
        packet[2] = static_cast<uint8_t>(0x84 | (packet[2] & 0x01));
        packet[3] = 0x80;
        packet[6] = 0;
        packet[7] = wantsAddress ? 1 : 0;
        packet[8] = packet[9] = packet[10] = packet[11] = 0;

        // Ce qui suivait la question (des options facultatives) est abandonné : la
        // réponse s'écrit juste après elle.
        if (!wantsAddress)
        {
            return questionEnd;
        }

        uint8_t* answer = packet + questionEnd;
        answer[0] = 0xC0;   // « le nom est celui de la question » : un renvoi à l'octet 12
        answer[1] = 0x0C;
        answer[2] = 0;      // type 1 : adresse IPv4
        answer[3] = 1;
        answer[4] = 0;      // classe 1 : Internet
        answer[5] = 1;
        answer[6] = 0;      // durée de validité, sur 4 octets : 60 secondes
        answer[7] = 0;
        answer[8] = 0;
        answer[9] = 60;
        answer[10] = 0;     // longueur de la donnée : 4 octets
        answer[11] = 4;
        answer[12] = address[0];
        answer[13] = address[1];
        answer[14] = address[2];
        answer[15] = address[3];
        return questionEnd + kDnsAnswerSize;
    }

} // namespace companion::web
