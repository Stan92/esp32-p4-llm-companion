// ============================================================================
// HttpClient.cpp — Une requête HTTPS « GET », toute simple
// ============================================================================
#include "HttpClient.h"

#include "esp_crt_bundle.h"    // les certificats des autorités reconnues, pour vérifier les sites HTTPS
#include "esp_http_client.h"   // le client HTTP d'ESP-IDF
#include "esp_log.h"

namespace companion::wifi {

    namespace {

        const char* TAG = "wifi.http";

        // Ce que la fonction d'écoute reçoit : où ranger la réponse, et jusqu'à quelle taille.
        struct Reception
        {
            std::string* body;
            size_t maxBody;
        };

        // Appelée par le client HTTP à chaque étape de la requête. Seule l'arrivée d'un
        // morceau de réponse nous intéresse : on l'ajoute à la chaîne de l'appelant.
        esp_err_t OnHttpEvent(esp_http_client_event_t* event)
        {
            if (event->event_id == HTTP_EVENT_ON_DATA && event->user_data != nullptr)
            {
                auto* reception = static_cast<Reception*>(event->user_data);
                if (reception->body->size() + event->data_len <= reception->maxBody)
                {
                    reception->body->append(static_cast<const char*>(event->data), event->data_len);
                }
            }

            return ESP_OK;
        }
    }

    bool HttpGet(const char* url, std::string& body, size_t maxBody)
    {
        body.clear();
        Reception reception{&body, maxBody};

        esp_http_client_config_t config = {};
        config.url = url;
        config.timeout_ms = 8000;
        config.event_handler = OnHttpEvent;
        config.user_data = &reception;
        // HTTPS : vérifier le certificat du site avec le lot d'autorités fourni par ESP-IDF.
        // Sans cette ligne, la connexion chiffrée serait refusée.
        config.crt_bundle_attach = esp_crt_bundle_attach;

        esp_http_client_handle_t client = esp_http_client_init(&config);
        if (client == nullptr)
        {
            return false;
        }

        // perform = envoyer la requête et lire toute la réponse (bloquant).
        const esp_err_t error = esp_http_client_perform(client);
        const int status = esp_http_client_get_status_code(client);
        esp_http_client_cleanup(client);

        if (error != ESP_OK || status != 200)
        {
            ESP_LOGW(TAG, "Requete echouee : %s, statut HTTP %d", esp_err_to_name(error), status);
            return false;
        }

        return true;
    }

} // namespace companion::wifi
