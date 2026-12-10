// ============================================================================
// CaptiveDns.cpp — Le serveur de noms du réseau créé par la carte
// ============================================================================
#include "CaptiveDns.h"

#include <cstring>

#include "DnsAnswer.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"   // socket, bind, recvfrom, sendto : les prises réseau

namespace companion::web {

    namespace {
        const char* TAG = "web.noms";

        // Le port des serveurs de noms, partout dans le monde.
        constexpr uint16_t kDnsPort = 53;

        // Une question tient en quelques dizaines d'octets ; 512 est le maximum prévu
        // par le format pour ce mode d'envoi.
        constexpr size_t kPacketSize = 512;
    }

    bool CaptiveDns::Start(const uint8_t address[4])
    {
        if (running_.load())
        {
            return true;
        }

        // Une tâche précédente finit peut-être encore de s'arrêter : on lui laisse le temps.
        for (int i = 0; i < 30 && alive_.load(); i++)
        {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        if (alive_.load())
        {
            return false;
        }

        memcpy(address_, address, sizeof(address_));
        running_.store(true);
        alive_.store(true);
        if (xTaskCreate(Task, "noms", 4096, this, 4, nullptr) != pdPASS)
        {
            running_.store(false);
            alive_.store(false);
            return false;
        }

        return true;
    }

    void CaptiveDns::Stop()
    {
        running_.store(false);
    }

    void CaptiveDns::Task(void* self)
    {
        auto* service = static_cast<CaptiveDns*>(self);

        // Une prise « UDP » : des paquets isolés, sans connexion (≈ UdpClient). On l'attache
        // au port 53 de toutes les adresses de la carte.
        const int prise = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        sockaddr_in ici = {};
        ici.sin_family = AF_INET;
        ici.sin_port = htons(kDnsPort);            // htons : range les octets dans l'ordre du réseau
        ici.sin_addr.s_addr = htonl(INADDR_ANY);
        if (prise < 0 || bind(prise, reinterpret_cast<sockaddr*>(&ici), sizeof(ici)) != 0)
        {
            ESP_LOGE(TAG, "Port %d impossible a ouvrir", kDnsPort);
            if (prise >= 0)
            {
                close(prise);
            }

            service->running_.store(false);
            service->alive_.store(false);
            vTaskDelete(nullptr);
            return;
        }

        // L'attente d'une question est bornée à une seconde : entre deux attentes, la
        // tâche regarde si on lui a demandé de s'arrêter.
        timeval attente = {};
        attente.tv_sec = 1;
        setsockopt(prise, SOL_SOCKET, SO_RCVTIMEO, &attente, sizeof(attente));
        ESP_LOGI(TAG, "Serveur de noms demarre");

        static uint8_t paquet[kPacketSize];   // "static" : hors de la pile de la tâche
        while (service->running_.load())
        {
            sockaddr_in demandeur = {};
            socklen_t taille = sizeof(demandeur);
            const int recu = recvfrom(prise, paquet, sizeof(paquet), 0, reinterpret_cast<sockaddr*>(&demandeur), &taille);
            if (recu <= 0)
            {
                continue;   // personne n'a rien demandé pendant cette seconde
            }

            const size_t longueur = BuildDnsAnswer(paquet, static_cast<size_t>(recu), sizeof(paquet), service->address_);
            if (longueur > 0)
            {
                sendto(prise, paquet, longueur, 0, reinterpret_cast<sockaddr*>(&demandeur), taille);
            }
        }

        close(prise);
        ESP_LOGI(TAG, "Serveur de noms arrete");
        service->alive_.store(false);
        vTaskDelete(nullptr);   // une tâche FreeRTOS ne « retourne » jamais : elle se supprime
    }

} // namespace companion::web
