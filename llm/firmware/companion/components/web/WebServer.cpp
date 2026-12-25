// ============================================================================
// WebServer.cpp — La page web de la carte
// ============================================================================
#include "WebServer.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>
#include <vector>

#include "HostName.h"          // IsValidHostName : le nom de la carte est aussi une adresse

#include "esp_heap_caps.h"     // heap_caps_malloc : réserver de la mémoire en PSRAM
#include "esp_http_server.h"   // le serveur web d'ESP-IDF
#include "esp_log.h"

namespace companion::web {

    namespace {
        const char* TAG = "web";

        // true : toute adresse inconnue est renvoyée vers la page (voir SetCaptive).
        // Écrit par la tâche principale, lu par celle du serveur : d'où std::atomic.
        std::atomic<bool> captive{false};

        // La page, rangée dans le firmware par l'éditeur de liens (EMBED_TXTFILES dans
        // CMakeLists.txt). Ces deux noms marquent son premier octet et celui qui suit le
        // dernier (un zéro final est ajouté : on ne l'envoie pas).
        extern const char kPageStart[] asm("_binary_page_html_start");
        extern const char kPageEnd[] asm("_binary_page_html_end");
        extern const char kWifiPageStart[] asm("_binary_wifi_html_start");
        extern const char kWifiPageEnd[] asm("_binary_wifi_html_end");
    extern const char kTracePageStart[] asm("_binary_capot_html_start");
    extern const char kTracePageEnd[] asm("_binary_capot_html_end");

        // Le navigateur ne doit rien garder en mémoire : les mesures changent sans cesse.
        void NoCache(httpd_req_t* request)
        {
            httpd_resp_set_hdr(request, "Cache-Control", "no-store");
        }

        // Écrit un texte entre guillemets dans du JSON. Les guillemets, les barres obliques
        // inverses et les caractères de commande sont protégés ; le reste (lettres
        // accentuées en UTF-8 comprises) passe tel quel.
        std::string JsonText(const std::string& text)
        {
            std::string out = "\"";
            for (const char c : text)
            {
                if (c == '"' || c == '\\')
                {
                    out += '\\';
                    out += c;
                }
                else if (static_cast<unsigned char>(c) < 0x20)
                {
                    out += ' ';
                }
                else
                {
                    out += c;
                }
            }

            out += '"';
            return out;
        }

        // « / » : la page.
        esp_err_t OnPage(httpd_req_t* request)
        {
            httpd_resp_set_type(request, "text/html; charset=utf-8");
            return httpd_resp_send(request, kPageStart, kPageEnd - kPageStart - 1);
        }

        // « /wifi » : la page par laquelle on donne à la carte le réseau de la maison.
        esp_err_t OnWifiPage(httpd_req_t* request)
        {
            httpd_resp_set_type(request, "text/html; charset=utf-8");
            NoCache(request);
            return httpd_resp_send(request, kWifiPageStart, kWifiPageEnd - kWifiPageStart - 1);
        }

        // « /capot » : la page qui montre le travail du modèle.
        esp_err_t OnTracePage(httpd_req_t* request)
        {
            httpd_resp_set_type(request, "text/html; charset=utf-8");
            NoCache(request);
            return httpd_resp_send(request, kTracePageStart, kTracePageEnd - kTracePageStart - 1);
        }

        // Envoie un JSON déjà écrit comme réponse à une requête.
        esp_err_t SendJson(httpd_req_t* request, const std::string& json)
        {
            httpd_resp_set_type(request, "application/json");
            NoCache(request);
            return httpd_resp_send(request, json.c_str(), json.size());
        }

        // Les mesures du moment en JSON. Les quatre fonctions « …Json » servent deux fois :
        // comme réponse à une requête ordinaire (/api/…) et comme contenu d'un envoi sur le
        // canal permanent (/ws). La page reçoit donc exactement la même chose des deux côtés.
        std::string StatusJson(IWebSource* source)
        {
            WebStatus status;
            source->Status(status);

            char numbers[264];
            snprintf(numbers, sizeof(numbers),
                     "\"capteur\":%s,\"mesure\":%s,\"temperature\":%d,\"humidite\":%d,\"pression\":%.1f,\"sens\":%d,"
                     "\"fenetre\":%s,\"heure\":%lu,\"decalage\":%d,\"horloge\":%s",
                     status.sensor ? "true" : "false", status.measured ? "true" : "false", status.temperatureTenths,
                     status.humidity,
                     static_cast<double>(status.pressureHpa), status.trendDirection, status.windowOpen ? "true" : "false",
                     static_cast<unsigned long>(status.epochSeconds), status.utcOffsetSeconds,
                     status.clockSet ? "true" : "false");

            return "{\"nom\":" + JsonText(status.name) + ",\"lieu\":" + JsonText(status.city) +
                   ",\"air\":" + JsonText(status.air) + ",\"tendance\":" + JsonText(status.trend) + "," + numbers + "}";
        }

        // « /api/etat » : les mesures du moment.
        esp_err_t OnStatus(httpd_req_t* request)
        {
            return SendJson(request, StatusJson(static_cast<IWebSource*>(request->user_ctx)));
        }

        // Une mesure des courbes : [heure, température en dixièmes, humidité, gaz en
        // centaines d'ohms, pression en dixièmes d'hectopascal].
        std::string SampleJson(const sensors::HistorySample& sample)
        {
            char one[56];
            snprintf(one, sizeof(one), "[%lu,%d,%d,%d,%u]", static_cast<unsigned long>(sample.epochSeconds),
                     sample.temperatureTenths, sample.humidity, sample.gasHundredOhms,
                     static_cast<unsigned>(sample.pressureTenths));
            return one;
        }

        // « /api/courbes » : les dernières 24 heures. Chaque mesure est un petit tableau
        // [heure, température en dixièmes, humidité, gaz en centaines d'ohms, pression en
        // dixièmes d'hectopascal] : cinq nombres plutôt que cinq noms répétés 288 fois.
        esp_err_t OnCurves(httpd_req_t* request)
        {
            auto* source = static_cast<IWebSource*>(request->user_ctx);
            static constexpr int kMost = sensors::EnvironmentHistory::kCapacity;
            auto* samples = static_cast<sensors::HistorySample*>(
                heap_caps_malloc(kMost * sizeof(sensors::HistorySample), MALLOC_CAP_SPIRAM));
            if (samples == nullptr)
            {
                return httpd_resp_send_500(request);
            }

            const int count = source->Recent(std::span<sensors::HistorySample>(samples, kMost));
            httpd_resp_set_type(request, "application/json");
            NoCache(request);

            // La réponse part par morceaux : inutile de la construire entière en mémoire.
            std::string chunk = "{\"mesures\":[";
            for (int i = 0; i < count; i++)
            {
                if (i > 0)
                {
                    chunk += ',';
                }
                chunk += SampleJson(samples[i]);
                if (chunk.size() > 1000)
                {
                    httpd_resp_send_chunk(request, chunk.c_str(), chunk.size());
                    chunk.clear();
                }
            }

            chunk += "]}";
            httpd_resp_send_chunk(request, chunk.c_str(), chunk.size());
            heap_caps_free(samples);
            return httpd_resp_send_chunk(request, nullptr, 0);   // un morceau vide : c'est la fin
        }

        // Un nombre en dixièmes écrit à la française : 231 devient « 23,1 ». Le tableur
        // français attend la virgule, et le point-virgule entre les colonnes.
        void Tenths(char* out, size_t size, int tenths)
        {
            const int positive = tenths < 0 ? -tenths : tenths;
            snprintf(out, size, "%s%d,%d", tenths < 0 ? "-" : "", positive / 10, positive % 10);
        }

        // « /journal.csv » : tout le journal, une ligne par mesure.
        esp_err_t OnJournal(httpd_req_t* request)
        {
            auto* source = static_cast<IWebSource*>(request->user_ctx);
            WebStatus status;
            source->Status(status);   // pour le décalage horaire du lieu

            // Jusqu'à 65 jours de mesures : 220 Ko, pris en PSRAM le temps de la réponse.
            const int capacity = source->JournalCapacity();
            auto* samples = static_cast<sensors::HistorySample*>(
                heap_caps_malloc(static_cast<size_t>(capacity) * sizeof(sensors::HistorySample), MALLOC_CAP_SPIRAM));
            if (samples == nullptr)
            {
                return httpd_resp_send_500(request);
            }

            const int count = source->Journal(std::span<sensors::HistorySample>(samples, static_cast<size_t>(capacity)));
            ESP_LOGI(TAG, "Journal demande : %d mesure(s)", count);

            httpd_resp_set_type(request, "text/csv; charset=utf-8");
            // « attachment » : le navigateur enregistre le fichier au lieu de l'afficher.
            httpd_resp_set_hdr(request, "Content-Disposition", "attachment; filename=\"journal.csv\"");
            NoCache(request);

            // Les trois premiers octets (« BOM ») disent au tableur que le texte est en UTF-8.
            std::string chunk = "\xEF\xBB\xBF" "date (heure locale);secondes depuis 1970;temp\xC3\xA9rature (\xC2\xB0" "C);"
                                "humidit\xC3\xA9 (%);gaz (kilo-ohms);pression (hPa)\r\n";
            esp_err_t result = ESP_OK;
            for (int i = 0; i < count && result == ESP_OK; i++)
            {
                const sensors::HistorySample& sample = samples[i];

                // La date en heure locale. Une mesure prise avant que la carte connaisse
                // l'heure (pas encore de Wi-Fi) a une date vide.
                char date[24] = "";
                if (sample.epochSeconds != 0)
                {
                    const time_t local = static_cast<time_t>(sample.epochSeconds) + status.utcOffsetSeconds;
                    struct tm parts;
                    gmtime_r(&local, &parts);
                    strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S", &parts);
                }

                char temperature[12];
                Tenths(temperature, sizeof(temperature), sample.temperatureTenths);
                char gas[12] = "";   // mesure de gaz absente : case vide
                if (sample.gasHundredOhms > 0)
                {
                    Tenths(gas, sizeof(gas), sample.gasHundredOhms);   // centaines d'ohms = dixièmes de kilo-ohm
                }

                char pressure[12] = "";   // pression absente : case vide
                if (sample.pressureTenths > 0)
                {
                    Tenths(pressure, sizeof(pressure), sample.pressureTenths);
                }

                char line[112];
                snprintf(line, sizeof(line), "%s;%lu;%s;%d;%s;%s\r\n", date,
                         static_cast<unsigned long>(sample.epochSeconds), temperature, sample.humidity, gas, pressure);
                chunk += line;
                if (chunk.size() > 1400)
                {
                    result = httpd_resp_send_chunk(request, chunk.c_str(), chunk.size());
                    chunk.clear();
                }
            }

            heap_caps_free(samples);
            if (result != ESP_OK)
            {
                return result;   // le navigateur a coupé : inutile d'insister
            }

            if (!chunk.empty())
            {
                httpd_resp_send_chunk(request, chunk.c_str(), chunk.size());
            }

            return httpd_resp_send_chunk(request, nullptr, 0);
        }

        // Les réglages en JSON.
        std::string SettingsJson(IWebSource* source)
        {
            WebSettings settings;
            std::string hint;
            source->Settings(settings, hint);

            char numbers[480];
            snprintf(numbers, sizeof(numbers),
                     "\"volume\":%d,\"luminosite\":%d,\"horloge\":%d,\"veille\":%s,\"extinction\":%d,"
                     "\"mouvement\":%s,\"accueil\":%s,\"citations\":%s,\"reveil\":%s,\"heure\":%d,\"minute\":%d,"
                     "\"jours\":%d,\"humeur\":%s,\"nuit\":%s,\"nuit_debut\":%d,\"nuit_fin\":%d,\"retourne\":%s",
                     settings.volume, settings.brightness, settings.idleSeconds, settings.autoStandby ? "true" : "false",
                     settings.offSeconds, settings.wakeOnMotion ? "true" : "false",
                     settings.greetings ? "true" : "false", settings.quotes ? "true" : "false",
                     settings.alarmEnabled ? "true" : "false", settings.alarmHour, settings.alarmMinute,
                     settings.alarmDays, settings.faceMood ? "true" : "false",
                     settings.nightEnabled ? "true" : "false", settings.nightFrom, settings.nightTo,
                     settings.flipped ? "true" : "false");
            return "{\"nom\":" + JsonText(settings.name) + ",\"prochaine\":" + JsonText(hint) + "," + numbers + "}";
        }

        // La réponse de /api/reglages, lue ou écrite.
        esp_err_t SendSettings(httpd_req_t* request, IWebSource* source)
        {
            return SendJson(request, SettingsJson(source));
        }

        // « /api/reglages », en lecture.
        esp_err_t OnSettingsRead(httpd_req_t* request)
        {
            return SendSettings(request, static_cast<IWebSource*>(request->user_ctx));
        }

        // Cherche "key" dans un corps « clé=valeur&clé=valeur » et lit sa valeur comme un
        // entier, ramené entre "low" et "high". false si la clé est absente : la valeur
        // en vigueur est alors gardée.
        bool ReadNumber(const char* body, const char* key, int low, int high, int& value)
        {
            char text[16];
            if (httpd_query_key_value(body, key, text, sizeof(text)) != ESP_OK)
            {
                return false;
            }

            value = std::clamp(static_cast<int>(strtol(text, nullptr, 10)), low, high);
            return true;
        }

        // « /api/reglages », en écriture : on part des réglages en vigueur, on remplace
        // ceux que la requête nomme, on contrôle, puis on demande au programme d'appliquer.
        esp_err_t OnSettingsWrite(httpd_req_t* request)
        {
            auto* source = static_cast<IWebSource*>(request->user_ctx);

            // Le corps de la requête : quelques dizaines d'octets. Au-delà de la place
            // prévue, ce n'est pas notre page qui écrit : on refuse.
            char body[384];
            if (request->content_len >= sizeof(body))
            {
                return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "requete trop longue");
            }

            size_t received = 0;
            while (received < request->content_len)
            {
                const int count = httpd_req_recv(request, body + received, request->content_len - received);
                if (count <= 0)
                {
                    return ESP_FAIL;   // connexion coupée
                }

                received += static_cast<size_t>(count);
            }

            body[received] = '\0';

            WebSettings settings;
            std::string unused;
            source->Settings(settings, unused);

            int flag = 0;
            ReadNumber(body, "volume", 0, 100, settings.volume);
            ReadNumber(body, "luminosite", 10, 100, settings.brightness);
            ReadNumber(body, "horloge", 0, 24 * 3600, settings.idleSeconds);
            ReadNumber(body, "extinction", 0, 24 * 3600, settings.offSeconds);
            ReadNumber(body, "heure", 0, 23, settings.alarmHour);
            ReadNumber(body, "minute", 0, 59, settings.alarmMinute);
            ReadNumber(body, "jours", 0, 127, settings.alarmDays);
            if (ReadNumber(body, "veille", 0, 1, flag))
            {
                settings.autoStandby = flag != 0;
            }
            if (ReadNumber(body, "mouvement", 0, 1, flag))
            {
                settings.wakeOnMotion = flag != 0;
            }
            if (ReadNumber(body, "retourne", 0, 1, flag))
            {
                settings.flipped = flag != 0;
            }
            if (ReadNumber(body, "accueil", 0, 1, flag))
            {
                settings.greetings = flag != 0;
            }
            if (ReadNumber(body, "humeur", 0, 1, flag))
            {
                settings.faceMood = flag != 0;
            }
            if (ReadNumber(body, "nuit", 0, 1, flag))
            {
                settings.nightEnabled = flag != 0;
            }
            ReadNumber(body, "nuit_debut", 0, 1439, settings.nightFrom);
            ReadNumber(body, "nuit_fin", 0, 1439, settings.nightTo);
            if (ReadNumber(body, "citations", 0, 1, flag))
            {
                settings.quotes = flag != 0;
            }
            if (ReadNumber(body, "reveil", 0, 1, flag))
            {
                settings.alarmEnabled = flag != 0;
            }

            // Le nom : il devient une adresse, donc lettres minuscules, chiffres et tirets
            // seulement. La page le met déjà en forme ; on revérifie ici, car rien n'oblige
            // une requête à venir de notre page.
            char name[kHostNameMaxLength + 8];
            const esp_err_t found = httpd_query_key_value(body, "nom", name, sizeof(name));
            if (found == ESP_OK)
            {
                if (!IsValidHostName(name))
                {
                    return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "nom refuse");
                }

                settings.name = name;
            }
            else if (found != ESP_ERR_NOT_FOUND)
            {
                return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "nom refuse");   // trop long
            }

            source->Change(settings);
            return SendSettings(request, source);
        }

        // Lit le corps d'une requête dans "body" et le termine par un zéro. false : le
        // corps ne tient pas (la réponse d'erreur est alors déjà partie) ou la connexion
        // s'est coupée.
        bool ReadBody(httpd_req_t* request, char* body, size_t size)
        {
            if (request->content_len >= size)
            {
                httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "requete trop longue");
                return false;
            }

            size_t received = 0;
            while (received < request->content_len)
            {
                const int count = httpd_req_recv(request, body + received, request->content_len - received);
                if (count <= 0)
                {
                    return false;
                }

                received += static_cast<size_t>(count);
            }

            body[received] = '\0';
            return true;
        }

        // Cherche "key" dans un corps « clé=valeur&clé=valeur » et rend sa valeur en
        // clair. Un navigateur y écrit une espace « + » et tout caractère spécial « %XX »
        // (son code en hexadécimal) : on défait les deux. false si la clé est absente ou
        // la valeur trop longue.
        //   capacity : la place accordée à la valeur telle qu'elle est écrite dans le corps
        //              (un caractère accentué y occupe six octets : « %C3%A9 »).
        bool FormValue(const char* body, const char* key, std::string& value, size_t capacity = 200)
        {
            std::string buffer(capacity, '\0');   // sur le tas : la pile de la tâche est petite
            char* raw = buffer.data();
            if (httpd_query_key_value(body, key, raw, capacity) != ESP_OK)
            {
                return false;
            }

            value.clear();
            for (size_t i = 0; raw[i] != '\0'; i++)
            {
                const auto hex = [](char c) { return isxdigit(static_cast<unsigned char>(c)) != 0; };
                if (raw[i] == '+')
                {
                    value += ' ';
                }
                else if (raw[i] == '%' && hex(raw[i + 1]) && hex(raw[i + 2]))
                {
                    const char code[3] = {raw[i + 1], raw[i + 2], '\0'};
                    value += static_cast<char>(strtol(code, nullptr, 16));
                    i += 2;
                }
                else
                {
                    value += raw[i];
                }
            }

            return true;
        }

        // L'état du Wi-Fi en JSON.
        std::string WifiJson(IWebSource* source)
        {
            WebWifi wifi;
            source->Wifi(wifi);
            WebStatus status;
            source->Status(status);   // pour le nom de la carte, qui donne son adresse « nom.local »
            return std::string("{\"carte\":") + JsonText(status.name) +
                   ",\"point_acces\":" + (wifi.accessPoint ? "true" : "false") +
                   ",\"connecte\":" + (wifi.connected ? "true" : "false") +
                   ",\"reseau\":" + JsonText(wifi.network) + ",\"adresse\":" + JsonText(wifi.address) +
                   ",\"essai\":" + JsonText(wifi.attempt) +
                   ",\"mot_de_passe\":" + JsonText(wifi.accessPointPassword) +
                   ",\"cote\":" + std::to_string(wifi.qrSize) + ",\"code\":" + JsonText(wifi.qrCells) + "}";
        }

        // La réponse de /api/wifi, lue ou écrite.
        esp_err_t SendWifi(httpd_req_t* request, IWebSource* source)
        {
            return SendJson(request, WifiJson(source));
        }

        // « /api/wifi », en lecture.
        esp_err_t OnWifiRead(httpd_req_t* request)
        {
            return SendWifi(request, static_cast<IWebSource*>(request->user_ctx));
        }

        // « /api/reseaux » : les réseaux à portée de la carte. Seulement quand la carte a
        // créé son propre réseau : c'est le seul moment où la page propose d'en changer.
        esp_err_t OnNetworks(httpd_req_t* request)
        {
            auto* source = static_cast<IWebSource*>(request->user_ctx);
            WebWifi wifi;
            source->Wifi(wifi);
            std::vector<WebNetwork> networks;
            if (wifi.accessPoint)
            {
                source->Networks(networks);
            }

            std::string json = "{\"reseaux\":[";
            for (size_t i = 0; i < networks.size(); i++)
            {
                json += (i == 0 ? "{\"nom\":" : ",{\"nom\":") + JsonText(networks[i].name) +
                        ",\"signal\":" + std::to_string(networks[i].signal) +
                        ",\"ferme\":" + (networks[i].secured ? "true" : "false") + "}";
            }

            json += "]}";
            httpd_resp_set_type(request, "application/json");
            NoCache(request);
            return httpd_resp_send(request, json.c_str(), json.size());
        }

        // « /api/wifi », en écriture : la page donne le réseau à rejoindre. Rien de ce
        // corps ne va dans un log : il contient un mot de passe.
        esp_err_t OnWifiWrite(httpd_req_t* request)
        {
            auto* source = static_cast<IWebSource*>(request->user_ctx);
            char body[384];
            if (!ReadBody(request, body, sizeof(body)))
            {
                return ESP_FAIL;
            }

            // Changer de réseau n'est permis que depuis le réseau créé par la carte, donc
            // avec son mot de passe, affiché sur son écran. Une fois la carte sur le réseau
            // de la maison, cette porte est fermée.
            WebWifi wifi;
            source->Wifi(wifi);
            if (!wifi.accessPoint)
            {
                return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN, "seulement depuis le reseau de la carte");
            }

            // Un nom de réseau fait 1 à 32 octets ; un mot de passe 8 à 64, ou aucun pour
            // un réseau ouvert.
            std::string network;
            std::string password;
            FormValue(body, "motdepasse", password);
            if (!FormValue(body, "nom", network) || network.empty() || network.size() > 32 || password.size() > 64 ||
                (!password.empty() && password.size() < 8))
            {
                return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "reseau ou mot de passe refuse");
            }

            source->Connect(network, password);
            return SendWifi(request, source);
        }

        // « /api/wifi/vu » : la page vient d'afficher « La carte est connectée ».
        esp_err_t OnResultSeen(httpd_req_t* request)
        {
            static_cast<IWebSource*>(request->user_ctx)->ResultSeen();
            httpd_resp_set_type(request, "application/json");
            return httpd_resp_send(request, "{}", 2);
        }

        // « /api/heure » : la page donne l'heure du navigateur. Une carte sans Internet
        // n'a aucun autre moyen de la connaître.
        esp_err_t OnTime(httpd_req_t* request)
        {
            auto* source = static_cast<IWebSource*>(request->user_ctx);
            char body[96];
            if (!ReadBody(request, body, sizeof(body)))
            {
                return ESP_FAIL;
            }

            char text[16];
            if (httpd_query_key_value(body, "secondes", text, sizeof(text)) != ESP_OK)
            {
                return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "heure absente");
            }

            // Une date d'avant 2024 est celle d'un appareil lui-même déréglé : refusée.
            const unsigned long seconds = strtoul(text, nullptr, 10);
            if (seconds < 1704067200UL || seconds > 0xFFFFFFFFUL)
            {
                return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "heure refusee");
            }

            // Le décalage du lieu : de -12 à +14 heures sur Terre.
            int offset = 0;
            ReadNumber(body, "decalage", -12 * 3600, 14 * 3600, offset);
            source->SetTime(static_cast<uint32_t>(seconds), offset);

            httpd_resp_set_type(request, "application/json");
            return httpd_resp_send(request, "{}", 2);
        }

        // Combien de messages attendent d'être lus, en JSON. "result" dit ce que la carte
        // a fait d'un message qu'on vient de lui envoyer (vide quand on ne fait que lire).
        std::string MessagesJson(IWebSource* source, const char* result)
        {
            int waiting = 0;
            int capacity = 0;
            source->Messages(waiting, capacity);
            char json[96];
            snprintf(json, sizeof(json), "{\"resultat\":\"%s\",\"attente\":%d,\"max\":%d}", result, waiting, capacity);
            return json;
        }

        // La réponse de /api/message, lue ou écrite.
        esp_err_t SendMessages(httpd_req_t* request, IWebSource* source, const char* result)
        {
            return SendJson(request, MessagesJson(source, result));
        }

        esp_err_t OnMessagesRead(httpd_req_t* request)
        {
            return SendMessages(request, static_cast<IWebSource*>(request->user_ctx), "");
        }

        // « /api/message », en écriture : un message à montrer sur la carte. Le corps est
        // celui d'un formulaire : « texte=…&detail=…&etat=… ». Seul « texte » est obligatoire.
        // La page peut envoyer à la place un DESSIN : « dessin=… », les traits tracés au
        // doigt, avec « texte » pour légende facultative.
        // La page web l'envoie ainsi, et une ligne de commande aussi :
        //     curl http://la-carte.local/api/message -d "texte=Compilation terminée" -d "etat=ok"
        // Un refus répond par un code d'erreur HTTP ET par la raison en JSON : un script
        // peut se contenter du code, la page lit la raison.
        esp_err_t OnMessageWrite(httpd_req_t* request)
        {
            auto* source = static_cast<IWebSource*>(request->user_ctx);

            // Le corps peut être long (un caractère accentué y prend six octets, un dessin
            // jusqu'à 2 600) : sur le tas.
            constexpr size_t kMaxBody = 4400;
            std::string body(kMaxBody, '\0');
            if (!ReadBody(request, body.data(), kMaxBody))
            {
                return ESP_FAIL;
            }

            std::string text;
            std::string detail;
            std::string state;
            std::string drawing;
            const bool drawingSent = body.rfind("dessin=", 0) == 0 || body.find("&dessin=") != std::string::npos;
            if (drawingSent && (!FormValue(body.c_str(), "dessin", drawing, 2700) || drawing.empty()))
            {
                // Un dessin annoncé mais vide, ou trop long pour être lu.
                httpd_resp_set_status(request, "400 Bad Request");
                return SendMessages(request, source, "dessin_refuse");
            }

            if (!FormValue(body.c_str(), "texte", text, 1500) && !drawingSent)
            {
                httpd_resp_set_status(request, "400 Bad Request");
                return SendMessages(request, source, "vide");
            }

            FormValue(body.c_str(), "detail", detail, 800);
            FormValue(body.c_str(), "etat", state, 16);

            int waiting = 0;
            const char* result = "ajoute";
            switch (source->PostMessage(text, detail, state, drawing, waiting))
            {
            case WebMessageResult::Added:
                break;
            case WebMessageResult::Replaced:
                result = "remplace";
                break;
            case WebMessageResult::Full:
                result = "plein";
                httpd_resp_set_status(request, "409 Conflict");
                break;
            case WebMessageResult::Empty:
                result = "vide";
                httpd_resp_set_status(request, "400 Bad Request");
                break;
            case WebMessageResult::TooLong:
                result = "trop_long";
                httpd_resp_set_status(request, "400 Bad Request");
                break;
            case WebMessageResult::BadDrawing:
                result = "dessin_refuse";
                httpd_resp_set_status(request, "400 Bad Request");
                break;
            }

            return SendMessages(request, source, result);
        }

        // -------------------------------------------------------------------
        // Les rappels à heure fixe
        // -------------------------------------------------------------------
        // La liste en JSON : {"resultat":"ok","rappels":[{"actif":true,"heure":8,…},…]}.
        esp_err_t SendReminders(httpd_req_t* request, IWebSource* source, const char* result)
        {
            std::vector<WebReminder> reminders;
            source->Reminders(reminders);

            std::string json = std::string("{\"resultat\":\"") + result + "\",\"rappels\":[";
            for (size_t i = 0; i < reminders.size(); i++)
            {
                const WebReminder& reminder = reminders[i];
                char numbers[96];
                snprintf(numbers, sizeof(numbers), "{\"actif\":%s,\"heure\":%d,\"minute\":%d,\"jours\":%d,\"texte\":",
                         reminder.enabled ? "true" : "false", reminder.hour, reminder.minute, reminder.days);
                json += (i > 0 ? "," : "") + std::string(numbers) + JsonText(reminder.text) + "}";
            }

            return SendJson(request, json + "]}");
        }

        // « /api/rappels », en lecture.
        esp_err_t OnRemindersRead(httpd_req_t* request)
        {
            return SendReminders(request, static_cast<IWebSource*>(request->user_ctx), "ok");
        }

        // « /api/rappels », en écriture : « n=0&actif=1&heure=8&minute=0&jours=127&texte=… ».
        // Les champs absents gardent la valeur que le rappel avait déjà.
        esp_err_t OnReminderWrite(httpd_req_t* request)
        {
            auto* source = static_cast<IWebSource*>(request->user_ctx);
            constexpr size_t kMaxBody = 1024;
            std::string body(kMaxBody, '\0');
            if (!ReadBody(request, body.data(), kMaxBody))
            {
                return ESP_FAIL;
            }

            std::vector<WebReminder> reminders;
            source->Reminders(reminders);
            int index = -1;
            // ReadNumber ramène la valeur dans ses bornes : on les prend larges, pour refuser nous-mêmes
            // un numéro qui n'existe pas au lieu de le ramener au dernier rappel.
            if (!ReadNumber(body.c_str(), "n", 0, 99, index) || index >= static_cast<int>(reminders.size()))
            {
                httpd_resp_set_status(request, "400 Bad Request");
                return SendReminders(request, source, "refuse");
            }

            WebReminder reminder = reminders[static_cast<size_t>(index)];
            int flag = 0;
            if (ReadNumber(body.c_str(), "actif", 0, 1, flag))
            {
                reminder.enabled = flag != 0;
            }
            ReadNumber(body.c_str(), "heure", 0, 23, reminder.hour);
            ReadNumber(body.c_str(), "minute", 0, 59, reminder.minute);
            ReadNumber(body.c_str(), "jours", 0, 127, reminder.days);
            FormValue(body.c_str(), "texte", reminder.text, 800);

            if (!source->SetReminder(index, reminder))
            {
                httpd_resp_set_status(request, "400 Bad Request");
                return SendReminders(request, source, "refuse");
            }

            return SendReminders(request, source, "ok");
        }

        // -------------------------------------------------------------------
        // La carte elle-même : redémarrage, arrêt, réseau de la carte
        // -------------------------------------------------------------------
        // « /api/carte », en écriture : « action=redemarrer », « action=arreter »,
        // « action=reseau&actif=1 » (ou 0). Toute autre demande est refusée.
        esp_err_t OnBoardWrite(httpd_req_t* request)
        {
            auto* source = static_cast<IWebSource*>(request->user_ctx);
            constexpr size_t kMaxBody = 128;
            std::string body(kMaxBody, '\0');
            if (!ReadBody(request, body.data(), kMaxBody))
            {
                return ESP_FAIL;
            }

            std::string action;
            FormValue(body.c_str(), "action", action, 32);
            int enabled = -1;
            ReadNumber(body.c_str(), "actif", 0, 1, enabled);

            if (action == "redemarrer")
            {
                source->Board(WebBoardAction::Restart);
            }
            else if (action == "arreter")
            {
                source->Board(WebBoardAction::Shutdown);
            }
            else if (action == "reseau" && enabled >= 0)
            {
                source->Board(enabled == 1 ? WebBoardAction::AccessPointOn : WebBoardAction::AccessPointOff);
            }
            else
            {
                httpd_resp_set_status(request, "400 Bad Request");
                return SendJson(request, "{\"resultat\":\"refuse\"}");
            }

            return SendJson(request, "{\"resultat\":\"ok\"}");
        }

        // -------------------------------------------------------------------
        // La liaison avec Kiwibi
        // -------------------------------------------------------------------
        esp_err_t SendKiwibi(httpd_req_t* request, IWebSource* source)
        {
            bool configured = false;
            bool connected = false;
            std::string lastError;   // un code fixe du SDK : pas de caractère à échapper
            unsigned errorCount = 0;
            source->Kiwibi(configured, connected, lastError, errorCount);
            return SendJson(request, std::string("{\"regle\":") + (configured ? "true" : "false") +
                                         ",\"relie\":" + (connected ? "true" : "false") +
                                         ",\"erreur\":\"" + lastError + "\",\"fois\":" + std::to_string(errorCount) + "}");
        }

        // « /api/kiwibi », en lecture : où en est la liaison. Le code n'est jamais rendu.
        esp_err_t OnKiwibiRead(httpd_req_t* request)
        {
            return SendKiwibi(request, static_cast<IWebSource*>(request->user_ctx));
        }

        // « /api/kiwibi », en écriture : « code=… », ou un code vide pour couper la liaison.
        esp_err_t OnKiwibiWrite(httpd_req_t* request)
        {
            auto* source = static_cast<IWebSource*>(request->user_ctx);
            constexpr size_t kMaxBody = 4400;   // le code contient un certificat
            std::string body(kMaxBody, '\0');
            if (!ReadBody(request, body.data(), kMaxBody))
            {
                return ESP_FAIL;
            }

            std::string code;
            FormValue(body.c_str(), "code", code, kMaxBody);
            if (!source->ConnectKiwibi(code))
            {
                httpd_resp_set_status(request, "400 Bad Request");
            }
            return SendKiwibi(request, source);
        }

        // -------------------------------------------------------------------
        // « Sous le capot » : le relevé de la dernière réponse du modèle
        // -------------------------------------------------------------------
        // Un nombre à une décimale, écrit à la suite d'un texte JSON.
        void AppendNumber(std::string& json, float value)
        {
            char text[24];
            snprintf(text, sizeof(text), "%.1f", static_cast<double>(value));
            json += text;
        }

        // Le relevé en JSON. Les noms sont courts dans la partie répétée (un objet par
        // token) : « t » le token, « p » sa probabilité en pour cent, « ms » son temps de
        // calcul, « n » le nombre de tokens permis, « c » les trois favoris du modèle.
        std::string TraceJson(IWebSource* source)
        {
            WebTrace trace;
            source->Trace(trace);

            std::string json = "{\"numero\":" + std::to_string(trace.number) +
                               ",\"origine\":" + JsonText(trace.origin) + ",\"demande\":" + JsonText(trace.request) +
                               ",\"phrase\":" + JsonText(trace.phrase) + ",\"texte\":" + JsonText(trace.text) +
                               ",\"ok\":" + (trace.success ? "true" : "false") +
                               ",\"probleme\":" + JsonText(trace.problem) +
                               ",\"lus\":" + std::to_string(trace.readTokens) +
                               ",\"repris\":" + std::to_string(trace.reusedTokens) +
                               ",\"ecrits\":" + std::to_string(trace.writtenTokens) +
                               ",\"appels\":" + std::to_string(trace.modelCalls) +
                               ",\"vocabulaire\":" + std::to_string(trace.vocabulary) + ",\"ms\":";
            AppendNumber(json, trace.millis);
            json += ",\"temperature\":";
            AppendNumber(json, trace.temperature);
            json += ",\"top_p\":";
            AppendNumber(json, trace.topP);
            json += ",\"etapes\":[";

            bool firstStep = true;
            for (const WebTraceStep& step : trace.steps)
            {
                json += firstStep ? "" : ",";
                firstStep = false;
                if (!step.model)
                {
                    json += "{\"qui\":\"code\",\"texte\":" + JsonText(step.text) + "}";
                    continue;
                }

                json += "{\"qui\":\"modele\",\"tokens\":[";
                bool firstToken = true;
                for (const WebTraceToken& token : step.tokens)
                {
                    json += firstToken ? "" : ",";
                    firstToken = false;
                    json += "{\"t\":" + JsonText(token.text) + (token.end ? ",\"fin\":true" : "") + ",\"p\":";
                    AppendNumber(json, token.percent);
                    json += ",\"ms\":";
                    AppendNumber(json, token.millis);
                    json += ",\"n\":" + std::to_string(token.allowed) + ",\"c\":[";
                    for (int i = 0; i < 3; i++)
                    {
                        json += (i == 0 ? "[" : ",[") + JsonText(token.best[i].text) + ",";
                        AppendNumber(json, token.best[i].percent);
                        json += "]";
                    }
                    json += "]}";
                }
                json += "]}";
            }

            json += "]}";
            return json;
        }

        // « /api/capot », en lecture : le dernier relevé.
        esp_err_t OnTraceRead(httpd_req_t* request)
        {
            return SendJson(request, TraceJson(static_cast<IWebSource*>(request->user_ctx)));
        }

        // « /api/capot », en écriture : « demande=meteo » pose cette demande au modèle. La
        // carte répond sur son écran comme pour une tuile ; le relevé suit par le canal.
        //     curl http://la-carte.local/api/capot -d "demande=parapluie"
        esp_err_t OnTraceWrite(httpd_req_t* request)
        {
            auto* source = static_cast<IWebSource*>(request->user_ctx);
            char body[96];
            if (!ReadBody(request, body, sizeof(body)))
            {
                return ESP_FAIL;
            }

            std::string intent;
            if (!FormValue(body, "demande", intent, 48) || !source->Ask(intent))
            {
                httpd_resp_set_status(request, "400 Bad Request");
                return SendJson(request, "{\"resultat\":\"refuse\"}");
            }

            return SendJson(request, "{\"resultat\":\"ok\"}");
        }

        // -------------------------------------------------------------------
        // Le canal permanent : « /ws »
        // -------------------------------------------------------------------
        // Une requête ordinaire est une question suivie d'une réponse, puis c'est fini. Un
        // websocket commence comme une requête (la « poignée de main ») puis la connexion
        // RESTE OUVERTE, et chacun des deux côtés peut y écrire quand il veut, par petits
        // paquets appelés « trames ». La carte s'en sert pour prévenir la page.
        //
        // Chaque trame envoyée est un texte JSON : {"sujet":"etat","donnees":{…}}.
        // Les sujets : etat, reglages, messages, wifi, sante (les mêmes contenus que
        // /api/…), et point (une nouvelle mesure à ajouter au bout des courbes).
        //
        // Dans l'autre sens, la page n'envoie qu'un mot, « tout » : à son branchement, puis
        // de temps en temps pour s'assurer que la carte est toujours là. La carte répond
        // par tous les sujets.
        //
        // Tout ce qui suit s'exécute dans la tâche du serveur web : pas de verrou à prendre.
        constexpr int kTopics = 5;
        const char* const kTopicNames[kTopics] = {"etat", "reglages", "messages", "wifi", "sante"};
        constexpr int kMaxClients = 8;   // plus que le serveur n'accepte de connexions

        struct Channel
        {
            httpd_handle_t server = nullptr;
            IWebSource* source = nullptr;
            std::string sent[kTopics];           // le dernier contenu envoyé pour chaque sujet
            std::string lastSample;              // la dernière mesure des courbes déjà connue
            bool sampleKnown = false;            // false : lastSample n'a encore jamais été relevée
            uint32_t traceSent = 0;              // le numéro du dernier relevé « sous le capot » envoyé
            std::atomic<bool> queued{false};     // true : un passage est déjà demandé, pas la peine d'en empiler
        };
        Channel channel;

        int ChannelClients(int* sockets);   // écrite plus bas

        // La santé de la carte en JSON : sa mémoire (relevée par le programme) et le
        // nombre de pages branchées sur le canal (que seul le serveur connaît).
        std::string HealthJson(IWebSource* source)
        {
            WebHealth health;
            source->Health(health);
            int sockets[kMaxClients];
            char json[160];
            snprintf(json, sizeof(json),
                     "{\"libre\":%d,\"plus_bas\":%d,\"bloc\":%d,\"psram\":%d,\"allumee\":%lu,\"pages\":%d}",
                     health.freeKb, health.lowestKb, health.largestKb, health.psramFreeKb,
                     static_cast<unsigned long>(health.uptimeSeconds), ChannelClients(sockets));
            return json;
        }

        // « /api/sante » : la même chose pour une requête ordinaire.
        esp_err_t OnHealth(httpd_req_t* request)
        {
            return SendJson(request, HealthJson(static_cast<IWebSource*>(request->user_ctx)));
        }

        std::string TopicJson(IWebSource* source, int topic)
        {
            switch (topic)
            {
            case 0:  return StatusJson(source);
            case 1:  return SettingsJson(source);
            case 2:  return MessagesJson(source, "");
            case 3:  return WifiJson(source);
            default: return HealthJson(source);
            }
        }

        // La trame d'un sujet : son nom et son contenu dans une même enveloppe.
        std::string Envelope(const char* topic, const std::string& data)
        {
            return std::string("{\"sujet\":\"") + topic + "\",\"donnees\":" + data + "}";
        }

        httpd_ws_frame_t TextFrame(const std::string& text)
        {
            httpd_ws_frame_t frame = {};
            frame.type = HTTPD_WS_TYPE_TEXT;
            // L'interface du serveur demande un pointeur modifiable, mais ne fait que lire.
            frame.payload = reinterpret_cast<uint8_t*>(const_cast<char*>(text.data()));
            frame.len = text.size();
            return frame;
        }

        // Les connexions qui sont des canaux (les autres sont des requêtes en cours).
        int ChannelClients(int* sockets)
        {
            size_t count = kMaxClients;
            int all[kMaxClients];
            if (httpd_get_client_list(channel.server, &count, all) != ESP_OK)
            {
                return 0;
            }

            int found = 0;
            for (size_t i = 0; i < count; i++)
            {
                if (httpd_ws_get_fd_info(channel.server, all[i]) == HTTPD_WS_CLIENT_WEBSOCKET)
                {
                    sockets[found++] = all[i];
                }
            }

            return found;
        }

        void SendToAll(const int* sockets, int count, const std::string& text)
        {
            httpd_ws_frame_t frame = TextFrame(text);
            for (int i = 0; i < count; i++)
            {
                // Un envoi qui échoue (page fermée à l'instant) n'empêche pas les autres :
                // le serveur fermera cette connexion de lui-même.
                httpd_ws_send_frame_async(channel.server, sockets[i], &frame);
            }
        }

        // Le passage demandé par Publish : chercher ce qui a changé, l'envoyer.
        void PublishWork(void* /*argument*/)
        {
            channel.queued.store(false);
            int sockets[kMaxClients];
            const int clients = ChannelClients(sockets);

            // La dernière mesure des courbes est relevée même sans page branchée : c'est
            // ce qui permet de reconnaître une mesure NOUVELLE quand une page arrive.
            sensors::HistorySample last[1];
            if (channel.source->Recent(std::span<sensors::HistorySample>(last, 1)) == 1)
            {
                const std::string sample = SampleJson(last[0]);
                if (channel.sampleKnown && sample != channel.lastSample && clients > 0)
                {
                    SendToAll(sockets, clients, Envelope("point", sample));
                }

                channel.lastSample = sample;
                channel.sampleKnown = true;
            }

            if (clients == 0)
            {
                return;   // personne n'écoute : rien à fabriquer
            }

            for (int topic = 0; topic < kTopics; topic++)
            {
                std::string json = TopicJson(channel.source, topic);
                if (json != channel.sent[topic])
                {
                    SendToAll(sockets, clients, Envelope(kTopicNames[topic], json));
                    channel.sent[topic] = std::move(json);
                }
            }

            // Le relevé « sous le capot » : plusieurs kilo-octets, fabriqués seulement quand
            // le modèle vient de répondre (son numéro a changé).
            const uint32_t trace = channel.source->TraceNumber();
            if (trace != channel.traceSent)
            {
                SendToAll(sockets, clients, Envelope("capot", TraceJson(channel.source)));
                channel.traceSent = trace;
            }
        }

        // « /ws » : la poignée de main, puis chaque trame reçue de la page.
        esp_err_t OnChannel(httpd_req_t* request)
        {
            if (request->method == HTTP_GET)
            {
                return ESP_OK;   // la poignée de main : le serveur l'a déjà faite, rien à ajouter
            }

            // La trame reçue : on n'en attend que de très courtes. Une première lecture de
            // longueur zéro donne sa taille ; au-delà de la place prévue, on l'ignore.
            httpd_ws_frame_t received = {};
            uint8_t text[32] = {};
            if (httpd_ws_recv_frame(request, &received, 0) != ESP_OK)
            {
                return ESP_FAIL;
            }
            if (received.len >= sizeof(text))
            {
                return ESP_FAIL;   // pas une de nos pages : la connexion est fermée
            }
            received.payload = text;
            if (received.len > 0 && httpd_ws_recv_frame(request, &received, received.len) != ESP_OK)
            {
                return ESP_FAIL;
            }
            if (received.type != HTTPD_WS_TYPE_TEXT)
            {
                return ESP_OK;
            }

            // Quoi que la page ait écrit, la réponse est la même : l'état complet, à elle seule.
            auto* source = static_cast<IWebSource*>(request->user_ctx);
            for (int topic = 0; topic < kTopics; topic++)
            {
                const std::string envelope = Envelope(kTopicNames[topic], TopicJson(source, topic));
                httpd_ws_frame_t frame = TextFrame(envelope);
                if (httpd_ws_send_frame(request, &frame) != ESP_OK)
                {
                    return ESP_FAIL;
                }
            }

            return ESP_OK;
        }

        // Une adresse que le serveur ne connaît pas. En temps normal : l'erreur 404.
        // Quand la carte a créé son propre réseau, un téléphone qui le rejoint teste
        // l'accès à Internet en demandant une page connue de son fabricant ; grâce au
        // serveur de noms de la carte (CaptiveDns), cette demande arrive ici. On répond
        // « va voir à cette adresse » : le téléphone comprend que le réseau a une page
        // d'accueil, et l'ouvre. Cette page d'accueil est la page « Wi-Fi » : sur ce
        // réseau, c'est pour elle qu'on vient.
        esp_err_t OnNotFound(httpd_req_t* request, httpd_err_code_t /*erreur*/)
        {
            if (!captive.load())
            {
                return httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, "page inconnue");
            }

            httpd_resp_set_status(request, "302 Found");
            httpd_resp_set_hdr(request, "Location", "http://192.168.4.1/wifi");
            NoCache(request);
            // Certains téléphones veulent un contenu, même court, pour reconnaître le renvoi.
            return httpd_resp_send(request, "La page de la carte : http://192.168.4.1/wifi", HTTPD_RESP_USE_STRLEN);
        }
    }

    void WebServer::SetCaptive(bool on)
    {
        captive.store(on);
    }

    void WebServer::Publish()
    {
        // exchange rend l'ancienne valeur : si un passage attend déjà, on n'en ajoute pas.
        if (server_ == nullptr || channel.queued.exchange(true))
        {
            return;
        }

        // httpd_queue_work fait exécuter la fonction par la tâche du serveur : c'est elle
        // seule qui a le droit d'écrire sur les connexions.
        if (httpd_queue_work(static_cast<httpd_handle_t>(server_), PublishWork, nullptr) != ESP_OK)
        {
            channel.queued.store(false);
        }
    }

    bool WebServer::Start(IWebSource& source)
    {
        if (server_ != nullptr)
        {
            return true;
        }

        source_ = &source;
        httpd_config_t config = HTTPD_DEFAULT_CONFIG();
        config.stack_size = 8192;          // les réponses se construisent sur le tas, pas sur la pile
        // Chaque page ouverte garde une connexion (son canal) et en ouvre d'autres, brèves,
        // pour ses requêtes : six laissent deux ou trois pages vivre ensemble.
        config.max_open_sockets = 6;
        config.lru_purge_enable = true;    // connexions toutes prises : la plus ancienne cède sa place
        config.max_uri_handlers = 28;      // le nombre d'adresses que le serveur accepte d'enregistrer (8 d'origine)

        httpd_handle_t server = nullptr;
        if (httpd_start(&server, &config) != ESP_OK)
        {
            ESP_LOGE(TAG, "Le serveur web n'a pas demarre");
            return false;
        }

        // Une ligne par adresse : le chemin, la méthode, la fonction. Chaque fonction
        // retrouve la source dans request->user_ctx (le « contexte » de l'adresse).
        struct Route
        {
            const char* uri;
            httpd_method_t method;
            esp_err_t (*handler)(httpd_req_t*);
        };
        const Route routes[] = {
            {"/", HTTP_GET, OnPage},
            {"/api/etat", HTTP_GET, OnStatus},
            {"/api/courbes", HTTP_GET, OnCurves},
            {"/journal.csv", HTTP_GET, OnJournal},
            {"/api/reglages", HTTP_GET, OnSettingsRead},
            {"/api/reglages", HTTP_POST, OnSettingsWrite},
            {"/wifi", HTTP_GET, OnWifiPage},
            {"/api/wifi", HTTP_GET, OnWifiRead},
            {"/api/wifi", HTTP_POST, OnWifiWrite},
            {"/api/wifi/vu", HTTP_POST, OnResultSeen},
            {"/api/reseaux", HTTP_GET, OnNetworks},
            {"/api/heure", HTTP_POST, OnTime},
            {"/api/message", HTTP_GET, OnMessagesRead},
            {"/api/message", HTTP_POST, OnMessageWrite},
            {"/capot", HTTP_GET, OnTracePage},
            {"/api/capot", HTTP_GET, OnTraceRead},
            {"/api/capot", HTTP_POST, OnTraceWrite},
            {"/api/sante", HTTP_GET, OnHealth},
            {"/api/rappels", HTTP_GET, OnRemindersRead},
            {"/api/rappels", HTTP_POST, OnReminderWrite},
            {"/api/carte", HTTP_POST, OnBoardWrite},
            {"/api/kiwibi", HTTP_GET, OnKiwibiRead},
            {"/api/kiwibi", HTTP_POST, OnKiwibiWrite},
        };
        for (const Route& route : routes)
        {
            httpd_uri_t address = {};   // tous les champs à zéro, puis ceux qui nous servent
            address.uri = route.uri;
            address.method = route.method;
            address.handler = route.handler;
            address.user_ctx = source_;
            httpd_register_uri_handler(server, &address);
        }

        // Le canal permanent : une adresse comme les autres, marquée « websocket ».
        httpd_uri_t live = {};
        live.uri = "/ws";
        live.method = HTTP_GET;
        live.handler = OnChannel;
        live.user_ctx = source_;
        live.is_websocket = true;
        httpd_register_uri_handler(server, &live);
        channel.server = server;
        channel.source = source_;

        // Toute autre adresse passe par OnNotFound.
        httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, OnNotFound);

        server_ = server;
        ESP_LOGI(TAG, "Serveur web demarre");
        return true;
    }

} // namespace companion::web
