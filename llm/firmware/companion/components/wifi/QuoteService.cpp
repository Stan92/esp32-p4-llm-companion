// ============================================================================
// QuoteService.cpp — La réserve de citations du jour
// ============================================================================
#include "QuoteService.h"

#include "esp_log.h"
#include "esp_random.h"   // esp_random() : le générateur de hasard matériel de la puce
#include "nvs.h"

#include "HttpClient.h"
#include "QuoteParser.h"

namespace companion::wifi {

    namespace {

        const char* TAG = "wifi.citations";

        constexpr const char* kUrl = "https://api.bonjourr.fr/quotes/classic/fr";

        // Mémoire permanente : les citations bout à bout, séparées par un retour à la ligne
        // (aucune n'en contient : le lecteur les remplace par des espaces), et leur jour.
        constexpr const char* kNamespace = "companion";
        constexpr const char* kQuotesKey = "quotes";
        constexpr const char* kDayKey = "quotes_day";

        // Le service répond en 3 Ko environ ; au-delà de cette taille on ne lit plus.
        constexpr size_t kMaxBody = 12 * 1024;
    }

    void QuoteService::Load()
    {
        quotes_.clear();
        day_ = -1;
        last_ = -1;

        nvs_handle_t memory;
        if (nvs_open(kNamespace, NVS_READONLY, &memory) != ESP_OK)
        {
            return;
        }

        // Un « blob » se lit en deux temps : sa taille d'abord, puis son contenu.
        size_t size = 0;
        if (nvs_get_blob(memory, kQuotesKey, nullptr, &size) == ESP_OK && size > 0 && size <= kMaxBytes)
        {
            std::string all(size, '\0');
            if (nvs_get_blob(memory, kQuotesKey, all.data(), &size) == ESP_OK)
            {
                size_t start = 0;
                while (start < all.size() && quotes_.size() < kMaxQuotes)
                {
                    size_t end = all.find('\n', start);
                    if (end == std::string::npos)
                    {
                        end = all.size();
                    }
                    if (end > start)
                    {
                        quotes_.push_back(all.substr(start, end - start));
                    }

                    start = end + 1;
                }
            }
        }

        nvs_get_i32(memory, kDayKey, &day_);
        nvs_close(memory);
        ESP_LOGI(TAG, "%d citation(s) en reserve, jour %d", Count(), static_cast<int>(day_));
    }

    void QuoteService::Save() const
    {
        std::string all;
        for (const std::string& quote : quotes_)
        {
            if (!all.empty())
            {
                all += '\n';
            }

            all += quote;
        }

        nvs_handle_t memory;
        if (nvs_open(kNamespace, NVS_READWRITE, &memory) != ESP_OK)
        {
            return;
        }

        nvs_set_blob(memory, kQuotesKey, all.data(), all.size());
        nvs_set_i32(memory, kDayKey, day_);
        nvs_commit(memory);
        nvs_close(memory);
    }

    bool QuoteService::Refresh(int32_t day, const Filter& keep)
    {
        std::string body;
        if (!HttpGet(kUrl, body, kMaxBody))
        {
            return false;
        }

        std::vector<std::string> received;
        ParseQuotes(body, received);

        // On garde celles qui conviennent, dans la limite du nombre et de la place.
        std::vector<std::string> kept;
        size_t bytes = 0;
        for (const std::string& quote : received)
        {
            if (kept.size() >= kMaxQuotes || bytes + quote.size() + 1 > kMaxBytes)
            {
                break;
            }
            if (keep && !keep(quote))
            {
                continue;
            }

            bytes += quote.size() + 1;
            kept.push_back(quote);
        }

        ESP_LOGI(TAG, "%d citation(s) recue(s), %d gardee(s)", static_cast<int>(received.size()),
                 static_cast<int>(kept.size()));
        if (kept.empty())
        {
            return false;   // la réserve précédente reste en service
        }

        quotes_ = std::move(kept);
        day_ = day;
        last_ = -1;
        Save();
        return true;
    }

    std::string QuoteService::Next()
    {
        if (quotes_.empty())
        {
            return "";
        }

        const int count = Count();
        int index = static_cast<int>(esp_random() % static_cast<uint32_t>(count));
        if (count > 1 && index == last_)
        {
            index = (index + 1) % count;   // pas deux fois la même de suite
        }

        last_ = index;
        return quotes_[static_cast<size_t>(index)];
    }

} // namespace companion::wifi
