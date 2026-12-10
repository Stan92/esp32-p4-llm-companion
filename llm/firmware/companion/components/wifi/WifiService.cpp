// ============================================================================
// WifiService.cpp — Connexion Wi-Fi, diagnostic des échecs, mémoire du réseau
// ============================================================================
#include "WifiService.h"

#include <algorithm>   // std::min
#include <cstring>     // memcpy, memset

#include "esp_event.h"            // la boucle d'événements d'ESP-IDF
#include "esp_log.h"
#include "esp_netif.h"            // la pile réseau (adresses IP)
#include "esp_wifi.h"             // les fonctions Wi-Fi (exécutées sur l'ESP32-C6 via esp_hosted)
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "nvs.h"

namespace companion::wifi {

    namespace {

        const char* TAG = "wifi";

        // Mémoire permanente : même espace de noms que les notes, deux clés de plus.
        constexpr const char* kNamespace = "companion";
        constexpr const char* kSsidKey = "wifi_ssid";
        constexpr const char* kPasswordKey = "wifi_pass";

        // Un « groupe d'événements » est un ensemble de drapeaux qu'une tâche peut attendre.
        // Ici un seul drapeau : « la tentative de connexion a un résultat ».
        // (≈ ManualResetEventSlim en C#.)
        constexpr EventBits_t kResultBit = BIT0;

        // Nombre de nouvelles tentatives avant de déclarer un échec.
        constexpr int kMaxRetries = 4;

    } // namespace

    const char* WifiService::Describe(WifiState state)
    {
        switch (state)
        {
            case WifiState::Connecting:    return "Wi-Fi : connexion...";
            case WifiState::Connected:     return "Wi-Fi : connect\xC3\xA9";
            case WifiState::WrongPassword: return "Wi-Fi : mot de passe refus\xC3\xA9";
            case WifiState::NotFound:      return "Wi-Fi : r\xC3\xA9seau introuvable";
            case WifiState::Failed:        return "Wi-Fi : \xC3\xA9" "chec";
            case WifiState::Off:
            default:                       return "Wi-Fi : aucun r\xC3\xA9seau";
        }
    }

    bool WifiService::Init()
    {
        if (initialized_)
        {
            return true;
        }

        // 1. La pile réseau et la boucle d'événements par défaut.
        //    ESP_ERR_INVALID_STATE = « déjà fait » : ce n'est pas une erreur pour nous.
        esp_err_t error = esp_netif_init();
        if (error != ESP_OK && error != ESP_ERR_INVALID_STATE)
        {
            ESP_LOGE(TAG, "esp_netif_init : %s", esp_err_to_name(error));
            return false;
        }

        error = esp_event_loop_create_default();
        if (error != ESP_OK && error != ESP_ERR_INVALID_STATE)
        {
            ESP_LOGE(TAG, "Boucle d'evenements : %s", esp_err_to_name(error));
            return false;
        }

        // 2. L'interface réseau « station » (= la carte est un appareil du réseau, pas une borne).
        esp_netif_create_default_wifi_sta();

        // 3. Le Wi-Fi lui-même. C'est ici que le P4 parle au C6 pour la première fois :
        //    si le firmware du C6 est absent ou incompatible, c'est cet appel qui échoue.
        wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
        error = esp_wifi_init(&config);
        if (error != ESP_OK)
        {
            ESP_LOGE(TAG, "esp_wifi_init : %s (la puce Wi-Fi ne repond pas ?)", esp_err_to_name(error));
            return false;
        }

        // 4. S'abonner aux événements. Le dernier paramètre "this" nous revient dans "self".
        //    Les casts convertissent nos méthodes vers le type de fonction attendu par ESP-IDF.
        events_ = xEventGroupCreate();
        esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                            reinterpret_cast<esp_event_handler_t>(&WifiService::OnWifiEvent), this, nullptr);
        esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                            reinterpret_cast<esp_event_handler_t>(&WifiService::OnIpEvent), this, nullptr);

        // 5. C'est NOUS qui gardons le réseau en mémoire (Save / Load), pas la pile Wi-Fi.
        esp_wifi_set_storage(WIFI_STORAGE_RAM);
        esp_wifi_set_mode(WIFI_MODE_STA);
        error = esp_wifi_start();
        if (error != ESP_OK)
        {
            ESP_LOGE(TAG, "esp_wifi_start : %s", esp_err_to_name(error));
            return false;
        }

        // Le nom du réseau enregistré, s'il y en a un (pour l'affichage).
        WifiCredentials saved;
        if (Load(saved))
        {
            ssid_ = saved.ssid;
        }

        initialized_ = true;
        ESP_LOGI(TAG, "Wi-Fi pret (reseau enregistre : %s)", ssid_.empty() ? "aucun" : "oui");
        return true;
    }

    bool WifiService::StartAccessPoint(const std::string& name, const std::string& password)
    {
        if (!initialized_ || name.empty() || name.size() > 32 || password.size() > 63 ||
            (!password.empty() && password.size() < 8))
        {
            return false;
        }

        // L'interface réseau du point d'accès : c'est elle qui porte l'adresse 192.168.4.1
        // et le petit serveur qui distribue les adresses (DHCP). Créée une seule fois.
        if (apNetif_ == nullptr)
        {
            esp_netif_t* netif = esp_netif_create_default_wifi_ap();
            apNetif_ = netif;

            // En même temps que son adresse, chaque appareil qui rejoint le réseau reçoit
            // deux renseignements. Ils se règlent serveur d'adresses arrêté.
            esp_netif_dhcps_stop(netif);

            //   1. « Le serveur de noms, c'est la carte. » Toute question du genre « quelle
            //      est l'adresse de exemple.com ? » nous arrivera donc.
            esp_netif_dns_info_t dns = {};
            dns.ip.type = ESP_IPADDR_TYPE_V4;
            dns.ip.u_addr.ip4.addr = ESP_IP4TOADDR(192, 168, 4, 1);
            esp_netif_set_dns_info(netif, ESP_NETIF_DNS_MAIN, &dns);
            uint8_t offerDns = 0x02;   // la valeur qui veut dire « annonce le serveur de noms »
            esp_netif_dhcps_option(netif, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER, &offerDns, sizeof(offerDns));

            //   2. « Ce réseau a une page d'accueil, la voici. » Les téléphones récents
            //      l'ouvrent d'eux-mêmes. Le serveur garde un pointeur vers ce texte, qui
            //      doit donc vivre toujours : d'où "static".
            static char portal[] = "http://192.168.4.1/wifi";
            esp_netif_dhcps_option(netif, ESP_NETIF_OP_SET, ESP_NETIF_CAPTIVEPORTAL_URI, portal, strlen(portal));

            esp_netif_dhcps_start(netif);
        }

        // Mode « les deux » : point d'accès ET appareil d'un réseau.
        esp_err_t error = esp_wifi_set_mode(WIFI_MODE_APSTA);
        if (error != ESP_OK)
        {
            ESP_LOGE(TAG, "Mode point d'acces : %s", esp_err_to_name(error));
            return false;
        }

        // wifi_config_t est une « union » : la même zone de mémoire lue soit comme une
        // configuration de station (.sta), soit comme celle d'un point d'accès (.ap).
        wifi_config_t config = {};
        memcpy(config.ap.ssid, name.data(), name.size());
        config.ap.ssid_len = static_cast<uint8_t>(name.size());
        memcpy(config.ap.password, password.data(), password.size());
        config.ap.authmode = password.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
        config.ap.max_connection = 2;   // un téléphone, et un second au cas où
        // Canal 0 : on laisse la puce choisir. Elle n'a qu'une radio : si la carte est
        // aussi connectée à un réseau, le point d'accès prend le canal de ce réseau.
        config.ap.channel = 0;

        error = esp_wifi_set_config(WIFI_IF_AP, &config);
        if (error != ESP_OK)
        {
            ESP_LOGE(TAG, "Configuration du point d'acces : %s", esp_err_to_name(error));
            return false;
        }

        apActive_.store(true);
        return true;
    }

    void WifiService::StopAccessPoint()
    {
        if (!initialized_ || !apActive_.load())
        {
            return;
        }

        // Retour au mode « appareil d'un réseau » : le point d'accès disparaît, et ceux
        // qui y étaient connectés sont congédiés.
        esp_wifi_set_mode(WIFI_MODE_STA);
        apActive_.store(false);
        apClients_.store(0);
        ESP_LOGI(TAG, "Point d'acces arrete");
    }

    int WifiService::Scan(std::vector<WifiNetwork>& networks, size_t most)
    {
        networks.clear();
        if (!initialized_ || state_.load() == WifiState::Connecting)
        {
            return -1;   // la radio est prise par une connexion en cours
        }

        // nullptr = réglages par défaut ; true = attendre la fin de la recherche.
        if (esp_wifi_scan_start(nullptr, true) != ESP_OK)
        {
            return -1;
        }

        // La puce garde la liste ; on en demande une copie, 24 réseaux au plus. Elle est
        // déjà triée du signal le plus fort au plus faible.
        uint16_t count = 0;
        esp_wifi_scan_get_ap_num(&count);
        count = std::min<uint16_t>(count, 24);
        std::vector<wifi_ap_record_t> records(count);
        if (count == 0 || esp_wifi_scan_get_ap_records(&count, records.data()) != ESP_OK)
        {
            esp_wifi_clear_ap_list();
            return 0;
        }

        for (uint16_t i = 0; i < count && networks.size() < most; i++)
        {
            // Le nom est un tableau d'octets terminé par un zéro. Un réseau caché a un nom vide.
            const std::string name = reinterpret_cast<const char*>(records[i].ssid);
            if (name.empty())
            {
                continue;
            }

            // Une box à plusieurs bornes annonce plusieurs fois le même nom : on garde la
            // première rencontrée, donc la plus forte.
            bool known = false;
            for (const WifiNetwork& network : networks)
            {
                known = known || network.ssid == name;
            }

            if (!known)
            {
                networks.push_back({name, records[i].rssi, records[i].authmode != WIFI_AUTH_OPEN});
            }
        }

        return static_cast<int>(networks.size());
    }

    // -----------------------------------------------------------------------
    // Les événements. ATTENTION : ces fonctions s'exécutent dans la tâche de la
    // boucle d'événements, pas dans celle qui a appelé Connect.
    // -----------------------------------------------------------------------
    void WifiService::OnWifiEvent(void* self, const char* /*base*/, int32_t id, void* data)
    {
        auto* service = static_cast<WifiService*>(self);

        // Les événements du point d'accès : il a démarré, un appareil arrive ou repart.
        if (id == WIFI_EVENT_AP_START)
        {
            ESP_LOGI(TAG, "Point d'acces demarre");
            return;
        }
        if (id == WIFI_EVENT_AP_STACONNECTED || id == WIFI_EVENT_AP_STADISCONNECTED)
        {
            const int change = id == WIFI_EVENT_AP_STACONNECTED ? 1 : -1;
            const int clients = std::max(service->apClients_.load() + change, 0);
            service->apClients_.store(clients);
            ESP_LOGI(TAG, "Point d'acces : %d appareil(s) connecte(s)", clients);
            return;
        }

        if (id != WIFI_EVENT_STA_DISCONNECTED)
        {
            return;
        }

        service->ip_.store(0);
        if (!service->wantConnection_.load())
        {
            // Déconnexion voulue (Forget, ou nouvelle connexion en préparation).
            return;
        }

        // Le réseau donne un numéro de « raison ». On en tire un diagnostic simple.
        const auto* event = static_cast<const wifi_event_sta_disconnected_t*>(data);
        WifiState diagnosis = WifiState::Failed;
        switch (event->reason)
        {
            case WIFI_REASON_AUTH_FAIL:
            case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
            case WIFI_REASON_HANDSHAKE_TIMEOUT:
            case WIFI_REASON_MIC_FAILURE:
                diagnosis = WifiState::WrongPassword;
                break;
            case WIFI_REASON_NO_AP_FOUND:
                diagnosis = WifiState::NotFound;
                break;
            default:
                break;
        }

        const bool wasConnected = service->state_.load() == WifiState::Connected;
        ESP_LOGW(TAG, "Deconnexion (raison %d)", static_cast<int>(event->reason));

        if (wasConnected)
        {
            // Le réseau est tombé alors que tout allait bien : on réessaie sans limite,
            // il reviendra peut-être (box redémarrée…).
            service->state_.store(WifiState::Connecting);
            service->retries_.store(0);
            esp_wifi_connect();
            return;
        }

        // Tentative en cours : quelques essais, puis on rend le diagnostic.
        if (service->retries_.fetch_add(1) < kMaxRetries)
        {
            esp_wifi_connect();
            return;
        }

        service->state_.store(diagnosis);
        xEventGroupSetBits(static_cast<EventGroupHandle_t>(service->events_), kResultBit);
    }

    void WifiService::OnIpEvent(void* self, const char* /*base*/, int32_t /*id*/, void* data)
    {
        auto* service = static_cast<WifiService*>(self);
        const auto* event = static_cast<const ip_event_got_ip_t*>(data);
        service->ip_.store(event->ip_info.ip.addr);
        service->retries_.store(0);
        service->state_.store(WifiState::Connected);
        xEventGroupSetBits(static_cast<EventGroupHandle_t>(service->events_), kResultBit);
    }

    // -----------------------------------------------------------------------
    // Connexion
    // -----------------------------------------------------------------------
    WifiState WifiService::Connect(const WifiCredentials& credentials, int timeoutMs)
    {
        if (!initialized_)
        {
            return WifiState::Failed;
        }

        // Quitter proprement le réseau précédent, sans déclencher de reconnexion.
        wantConnection_.store(false);
        esp_wifi_disconnect();

        // La structure de configuration : nom et mot de passe y sont des tableaux d'octets
        // de taille fixe (32 et 64), d'où les copies bornées.
        wifi_config_t config;
        std::memset(&config, 0, sizeof(config));
        std::memcpy(config.sta.ssid, credentials.ssid.data(), std::min(credentials.ssid.size(), sizeof(config.sta.ssid)));
        std::memcpy(config.sta.password, credentials.password.data(),
                    std::min(credentials.password.size(), sizeof(config.sta.password)));
        // Réseau protégé : refuser de se rabattre sur un réseau ouvert du même nom.
        config.sta.threshold.authmode = credentials.open ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA_PSK;
        // Accepter WPA2 comme WPA3 (« SAE ») selon ce que propose la box.
        config.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
        // Réseau caché : il faut le chercher sur tous les canaux.
        config.sta.scan_method = credentials.hidden ? WIFI_ALL_CHANNEL_SCAN : WIFI_FAST_SCAN;

        esp_err_t error = esp_wifi_set_config(WIFI_IF_STA, &config);
        if (error != ESP_OK)
        {
            ESP_LOGE(TAG, "Reglage du reseau refuse : %s", esp_err_to_name(error));
            state_.store(WifiState::Failed);
            return WifiState::Failed;
        }

        ssid_ = credentials.ssid;
        retries_.store(0);
        state_.store(WifiState::Connecting);
        xEventGroupClearBits(static_cast<EventGroupHandle_t>(events_), kResultBit);
        wantConnection_.store(true);

        // Le nom du réseau peut être écrit ; le mot de passe, jamais (seulement sa longueur).
        ESP_LOGI(TAG, "Connexion a \"%s\" (mot de passe : %u caracteres)", ssid_.c_str(),
                 static_cast<unsigned>(credentials.password.size()));

        error = esp_wifi_connect();
        if (error != ESP_OK)
        {
            ESP_LOGE(TAG, "esp_wifi_connect : %s", esp_err_to_name(error));
            wantConnection_.store(false);
            state_.store(WifiState::Failed);
            return WifiState::Failed;
        }

        // Attendre que l'un des deux gestionnaires lève le drapeau, ou la fin du délai.
        const EventBits_t bits = xEventGroupWaitBits(static_cast<EventGroupHandle_t>(events_), kResultBit,
                                                     pdTRUE, pdFALSE, pdMS_TO_TICKS(timeoutMs));
        if ((bits & kResultBit) == 0)
        {
            ESP_LOGW(TAG, "Pas de reponse en %d ms", timeoutMs);
            state_.store(WifiState::Failed);
        }

        const WifiState result = state_.load();
        if (result == WifiState::Connected)
        {
            ESP_LOGI(TAG, "Connecte, adresse %s", IpAddress().c_str());
            Save(credentials);
        }
        else
        {
            // Échec : ne pas insister en arrière-plan.
            wantConnection_.store(false);
            esp_wifi_disconnect();
            ESP_LOGW(TAG, "%s", Describe(result));
        }

        return result;
    }

    WifiState WifiService::ConnectSaved(int timeoutMs)
    {
        WifiCredentials saved;
        if (!Load(saved))
        {
            return WifiState::Off;
        }

        return Connect(saved, timeoutMs);
    }

    void WifiService::Forget()
    {
        wantConnection_.store(false);
        if (initialized_)
        {
            esp_wifi_disconnect();
        }

        nvs_handle_t handle = 0;
        if (nvs_open(kNamespace, NVS_READWRITE, &handle) == ESP_OK)
        {
            nvs_erase_key(handle, kSsidKey);
            nvs_erase_key(handle, kPasswordKey);
            nvs_commit(handle);
            nvs_close(handle);
        }

        ssid_.clear();
        state_.store(WifiState::Off);
        ESP_LOGI(TAG, "Reseau oublie");
    }

    int WifiService::ScanCount()
    {
        if (!initialized_)
        {
            return -1;
        }

        // nullptr = réglages par défaut ; true = attendre la fin de la recherche (2 à 3 secondes).
        if (esp_wifi_scan_start(nullptr, true) != ESP_OK)
        {
            return -1;
        }

        uint16_t count = 0;
        esp_wifi_scan_get_ap_num(&count);
        esp_wifi_clear_ap_list();   // rendre la mémoire de la liste, que nous ne lisons pas
        return count;
    }

    std::string WifiService::IpAddress() const
    {
        const uint32_t ip = ip_.load();
        if (ip == 0)
        {
            return "";
        }

        // L'adresse tient dans 4 octets, le premier dans les bits de poids faible.
        char text[16];
        snprintf(text, sizeof(text), "%u.%u.%u.%u", static_cast<unsigned>(ip & 0xFF), static_cast<unsigned>((ip >> 8) & 0xFF),
                 static_cast<unsigned>((ip >> 16) & 0xFF), static_cast<unsigned>(ip >> 24));
        return text;
    }

    // -----------------------------------------------------------------------
    // Mémoire permanente
    // -----------------------------------------------------------------------
    bool WifiService::HasSaved() const
    {
        WifiCredentials saved;
        return Load(saved);
    }

    void WifiService::Save(const WifiCredentials& credentials)
    {
        nvs_handle_t handle = 0;
        if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK)
        {
            ESP_LOGW(TAG, "NVS inaccessible : le reseau ne sera pas retenu");
            return;
        }

        // nvs_set_str enregistre une chaîne. Un réseau ouvert a un mot de passe vide.
        esp_err_t error = nvs_set_str(handle, kSsidKey, credentials.ssid.c_str());
        if (error == ESP_OK)
        {
            error = nvs_set_str(handle, kPasswordKey, credentials.password.c_str());
        }
        if (error == ESP_OK)
        {
            error = nvs_commit(handle);
        }
        if (error != ESP_OK)
        {
            ESP_LOGW(TAG, "Enregistrement du reseau impossible : %s", esp_err_to_name(error));
        }

        nvs_close(handle);
    }

    bool WifiService::Load(WifiCredentials& credentials) const
    {
        nvs_handle_t handle = 0;
        if (nvs_open(kNamespace, NVS_READONLY, &handle) != ESP_OK)
        {
            return false;
        }

        // nvs_get_str remplit un tampon ; "size" entre avec sa capacité et sort avec la
        // longueur lue, zéro final compris. 33 et 65 = tailles maximales + 1.
        char ssid[33] = {};
        char password[65] = {};
        size_t ssidSize = sizeof(ssid);
        size_t passwordSize = sizeof(password);
        const bool ok = nvs_get_str(handle, kSsidKey, ssid, &ssidSize) == ESP_OK &&
                        nvs_get_str(handle, kPasswordKey, password, &passwordSize) == ESP_OK && ssid[0] != '\0';
        nvs_close(handle);
        if (!ok)
        {
            return false;
        }

        credentials.ssid = ssid;
        credentials.password = password;
        credentials.open = credentials.password.empty();
        credentials.hidden = false;
        return true;
    }

} // namespace companion::wifi
