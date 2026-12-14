// ============================================================================
// LlmEngine.cpp — Chargement du modèle et boucle de génération
// ============================================================================

#include "LlmEngine.h"

#include <algorithm>   // std::count_if
#include <cmath>       // std::isfinite
#include <cstring>
#include <vector>

#include "MathOps.h"            // Softmax : des scores aux probabilités
#include "Profiler.h"
#include "QuantizedTransformer.h"
#include "Sampler.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"          // esp_timer_get_time() : microsecondes depuis le démarrage
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"      // vTaskDelay

namespace companion::llm {

    static const char* TAG = "llm.engine";

    // Un membre "static" d'une classe se déclare dans le .h et se DÉFINIT une fois dans un .cpp.
    int64_t Profiler::micros[static_cast<int>(Section::Count)] = {};

    float GenerationStats::TokensPerSecond() const
    {
        const int64_t micros = promptMicros + generationMicros;
        return micros > 0 ? modelCalls * 1e6f / micros : 0.0f;
    }

    bool LlmEngine::Load(const char* modelPartition, const char* tokenizerPartition,
                         WeightsLocation weights, BufferLocation buffers)
    {
        loaded_ = false;
        cachedTokens_.clear();   // un nouveau modèle : le cache KV repart de zéro
        sessionTokens_.clear();
        sessionSampler_.reset();

        // 1. Projeter les deux partitions en mémoire.
        if (!modelStorage_.Open(modelPartition) || !tokenizerStorage_.Open(tokenizerPartition))
        {
            return false;
        }

        // 2. Lire l'en-tête. Un fichier int8 commence par un nombre magique ; le format float
        //    n'en a pas : on essaie donc int8 d'abord, float ensuite.
        ModelConfig config;
        int groupSize = 0;
        quantized_ = QuantizedTransformer::ReadHeader(
            modelStorage_.Data(), modelStorage_.Size(), config, groupSize, modelBytes_);
        if (!quantized_)
        {
            if (!ModelConfig::Read(modelStorage_.Data(), modelStorage_.Size(), config))
            {
                ESP_LOGE(TAG, "En-tete du modele invalide : la partition '%s' est-elle flashee ?", modelPartition);
                return false;
            }

            modelBytes_ = ModelConfig::kHeaderSizeInBytes + config.ExpectedWeightCount() * sizeof(float);
        }

        if (modelBytes_ > modelStorage_.Size())
        {
            ESP_LOGE(TAG, "Modele de %u octets trop grand pour la partition (%u octets)",
                     static_cast<unsigned>(modelBytes_), static_cast<unsigned>(modelStorage_.Size()));
            return false;
        }

        // 3. Où lire le fichier pendant le calcul : dans la flash, ou dans une copie en PSRAM.
        //    Dans les deux cas l'adresse de départ est un multiple de 16 (partition projetée
        //    par pages de 64 Ko, tampon aligné sur 16 octets), et les en-têtes font 28 ou 256
        //    octets, multiples de 4 : les float du fichier tombent à des adresses alignées,
        //    et les reinterpret_cast (« considère ces octets comme des float ») sont sûrs.
        const uint8_t* fileData = modelStorage_.Data();
        if (weights == WeightsLocation::Psram)
        {
            // FloatBuffer compte en float : on arrondit la taille en octets au multiple de 4 supérieur.
            if (!weightsCopy_.Allocate((modelBytes_ + 3) / sizeof(float), MALLOC_CAP_SPIRAM))
            {
                ESP_LOGE(TAG, "PSRAM insuffisante pour copier %u Ko de modele",
                         static_cast<unsigned>(modelBytes_ / 1024));
                return false;
            }

            std::memcpy(weightsCopy_.Data(), fileData, modelBytes_);
            fileData = reinterpret_cast<const uint8_t*>(weightsCopy_.Data());
        }
        else
        {
            weightsCopy_.Free();
        }

        // 4. Créer le moteur qui correspond au format (tampons de travail + cache KV).
        const uint32_t bufferCaps =
            buffers == BufferLocation::InternalRam ? MALLOC_CAP_INTERNAL : MALLOC_CAP_SPIRAM;
        bool initialized = false;
        if (quantized_)
        {
            auto engine = std::make_unique<QuantizedTransformer>();
            initialized = engine->Init(config, groupSize, fileData, bufferCaps);
            // std::move : transfère la propriété de l'objet au membre (un unique_ptr ne se copie pas).
            transformer_ = std::move(engine);
        }
        else
        {
            auto engine = std::make_unique<Transformer>();
            const float* weightData =
                reinterpret_cast<const float*>(fileData + ModelConfig::kHeaderSizeInBytes);
            initialized = engine->Init(config, weightData, bufferCaps);
            transformer_ = std::move(engine);
        }

        if (!initialized)
        {
            ESP_LOGE(TAG, "Memoire insuffisante pour les tampons du modele");
            return false;
        }

        // 5. Charger le vocabulaire.
        if (!tokenizer_.Load(tokenizerStorage_.Data(), tokenizerStorage_.Size(), config.vocabSize))
        {
            ESP_LOGE(TAG, "Tokenizer invalide : la partition '%s' est-elle flashee ?", tokenizerPartition);
            return false;
        }

        ESP_LOGI(TAG, "Modele charge : dim %d, %d couches, %d tetes (%d KV), vocab %d, contexte %d",
                 config.dim, config.layerCount, config.headCount, config.kvHeadCount,
                 config.vocabSize, config.seqLen);
        if (quantized_)
        {
            ESP_LOGI(TAG, "Format : int8, groupes de %d", groupSize);
        }
        else
        {
            ESP_LOGI(TAG, "Format : float32");
        }

        ESP_LOGI(TAG, "Poids : %u Ko (%s) ; tampons : %u Ko (%s) ; cache KV : %u Ko (PSRAM)",
                 static_cast<unsigned>(modelBytes_ / 1024),
                 weights == WeightsLocation::Psram ? "copie en PSRAM" : "lus dans la flash",
                 static_cast<unsigned>(transformer_->BufferBytes() / 1024),
                 buffers == BufferLocation::InternalRam ? "RAM interne" : "PSRAM",
                 static_cast<unsigned>(transformer_->KvCacheBytes() / 1024));

        // La balise <result> (-1 si ce vocabulaire n'est pas celui du mode agent).
        resultTagId_ = tokenizer_.FindToken("<result>");

        loaded_ = true;
        return true;
    }

    std::string LlmEngine::Generate(const std::string& prompt, int maxTokens, float temperature,
                                    float topP, uint64_t seed)
    {
        stats_ = GenerationStats{};   // remise à zéro

        if (!loaded_ || maxTokens <= 0)
        {
            return {};   // chaîne vide
        }

        const ModelConfig& config = transformer_->Config();

        // Texte → tokens, avec BOS en tête.
        const std::vector<int> promptTokens = tokenizer_.Encode(prompt, /*addBos*/ true, /*addEos*/ false);
        const int promptCount = static_cast<int>(promptTokens.size());
        if (promptCount > config.seqLen)
        {
            ESP_LOGW(TAG, "Entree trop longue : %d tokens pour un contexte de %d", promptCount, config.seqLen);
            return {};
        }

        stats_.promptTokens = promptCount;

        // Nombre total d'appels au modèle : lire l'entrée, puis écrire la réponse,
        // sans dépasser la taille du contexte.
        int steps = promptCount - 1 + maxTokens;
        if (steps > config.seqLen)
        {
            steps = config.seqLen;
        }

        Sampler sampler(config.vocabSize, temperature, topP, seed);
        std::string output;

        // Réutilisation du cache KV : le cache d'une position ne dépend que des tokens placés
        // jusqu'à cette position. Si cette entrée commence comme la précédente (toutes commencent
        // par « <intent= », souvent par la même intention), ces positions sont déjà calculées :
        // on reprend juste après. Il faut tout de même recalculer le DERNIER token de l'entrée,
        // car c'est lui qui fournit les logits du premier token de la réponse.
        int reused = 0;
        while (reused < promptCount - 1 && reused < static_cast<int>(cachedTokens_.size()) &&
               cachedTokens_[reused] == promptTokens[reused])
        {
            reused++;
        }

        cachedTokens_.resize(reused);   // ce qui suivait dans le cache va être réécrit
        stats_.reusedTokens = reused;

        int position = reused;
        int token = promptTokens[position];     // le token donné au modèle à ce tour
        int previous = token;                   // pour le décodage du premier token écrit

        while (position < steps)
        {
            const int64_t start = esp_timer_get_time();

            // 1. Le modèle note tous les tokens possibles pour la suite. Pendant la lecture de
            //    l'entrée, la suite est déjà connue : on prévient le moteur qu'il n'a pas à
            //    calculer les logits (il remplit seulement son cache).
            const bool readingPrompt = position < promptCount - 1;
            std::span<float> logits = transformer_->Forward(token, position, /*needLogits*/ !readingPrompt);
            if (logits.empty())
            {
                ESP_LOGE(TAG, "Forward a refuse le token %d a la position %d", token, position);
                break;
            }

            cachedTokens_.push_back(token);     // ce token est maintenant dans le cache KV
            stats_.modelCalls++;

            // 2. Décider du token suivant : imposé tant qu'on lit l'entrée, choisi ensuite.
            const int next = readingPrompt ? promptTokens[position + 1] : sampler.Sample(logits);

            const int64_t elapsed = esp_timer_get_time() - start;
            if (readingPrompt)
            {
                stats_.promptMicros += elapsed;
            }
            else
            {
                stats_.generationMicros += elapsed;
            }

            position++;

            // 3. BOS = le modèle estime que la phrase est terminée.
            if (next == BpeTokenizer::kBosToken)
            {
                stats_.finished = true;
                break;
            }

            // 4. Garder le texte des tokens ÉCRITS par le modèle (pas celui de l'entrée).
            if (!readingPrompt)
            {
                tokenizer_.AppendToken(previous, next, output);
                stats_.generatedTokens++;
            }

            previous = next;
            token = next;

            // 5. Rendre la main 1 ms : sans cela, la tâche « idle » de ce cœur ne tourne
            //    jamais et le chien de garde (watchdog) redémarre la carte au bout de 5 s.
            //    Ce temps n'est pas compté dans les mesures.
            vTaskDelay(1);
        }

        // La réponse commence par l'espace qui la sépare de l'entrée : on le retire.
        if (!output.empty() && output[0] == ' ')
        {
            output.erase(0, 1);
        }

        return output;
    }

    // ========================================================================
    // La session (module 5)
    // ========================================================================

    bool LlmEngine::StartSession(const std::string& request, float temperature, float topP,
                                 uint64_t seed, ITokenConstraint* constraint)
    {
        stats_ = GenerationStats{};
        sessionTokens_.clear();
        sessionSampler_.reset();
        sessionConstraint_ = constraint;
        sessionStep_ = 0;

        if (!loaded_ || resultTagId_ == -1)
        {
            if (loaded_)
            {
                ESP_LOGE(TAG, "Le vocabulaire n'a pas la balise <result> : ce n'est pas le tokenizer du mode agent");
            }

            return false;
        }

        // BOS, puis la demande : début d'un texte, avec l'espace factice.
        sessionTokens_ = tokenizer_.Encode(request, /*addBos*/ true, /*addEos*/ false);
        stats_.promptTokens = static_cast<int>(sessionTokens_.size());

        // Réutilisation du cache KV, comme dans Generate : si cette demande commence comme
        // l'échange précédent, ces positions sont déjà calculées. On garde au plus tout sauf
        // le dernier token, qu'il faut relire pour obtenir les logits de la suite.
        size_t reused = 0;
        while (reused + 1 < sessionTokens_.size() && reused < cachedTokens_.size() &&
               cachedTokens_[reused] == sessionTokens_[reused])
        {
            reused++;
        }

        cachedTokens_.resize(reused);
        stats_.reusedTokens = static_cast<int>(reused);

        // emplace : construit le Sampler DANS l'optional, avec ces paramètres.
        sessionSampler_.emplace(transformer_->Config().vocabSize, temperature, topP, seed);
        if (sessionConstraint_ != nullptr)
        {
            sessionConstraint_->Reset(request);
        }

        return true;
    }

    void LlmEngine::SessionAppend(const std::string& text)
    {
        // Un morceau à la suite d'une balise : ni BOS, ni espace factice.
        const std::vector<int> tokens =
            tokenizer_.Encode(text, /*addBos*/ false, /*addEos*/ false, /*addDummyPrefix*/ false);
        // insert(fin, début, fin) : ajoute tous les éléments d'un vecteur à la suite d'un autre
        // (≈ AddRange en C#).
        sessionTokens_.insert(sessionTokens_.end(), tokens.begin(), tokens.end());
        stats_.promptTokens += static_cast<int>(tokens.size());
    }

    SessionStep LlmEngine::SessionGenerate(int maxTokens)
    {
        SessionStep step;
        if (!loaded_ || !sessionSampler_ || sessionTokens_.empty() || maxTokens <= 0)
        {
            return step;   // reason = Error
        }

        const size_t seqLen = static_cast<size_t>(transformer_->Config().seqLen);
        const int traceStep = sessionStep_++;

        // 1. Rattraper le retard : faire lire au modèle les tokens écrits depuis la dernière
        //    fois (la demande au premier tour, <result> et le résultat d'un outil ensuite).
        //    Seul le DERNIER a besoin de ses logits : ce sont eux qui donnent la suite.
        while (cachedTokens_.size() < sessionTokens_.size())
        {
            const size_t position = cachedTokens_.size();
            if (position >= seqLen)
            {
                step.reason = StopReason::ContextFull;
                return step;
            }

            const bool last = position + 1 == sessionTokens_.size();
            const int64_t start = esp_timer_get_time();
            sessionLogits_ = transformer_->Forward(sessionTokens_[position], static_cast<int>(position),
                                                   /*needLogits*/ last);
            stats_.promptMicros += esp_timer_get_time() - start;
            if (sessionLogits_.empty())
            {
                ESP_LOGE(TAG, "Forward a refuse le token a la position %u", static_cast<unsigned>(position));
                return step;
            }

            cachedTokens_.push_back(sessionTokens_[position]);
            stats_.modelCalls++;
            vTaskDelay(1);   // laisse tourner la tâche « idle » (chien de garde), voir Generate
        }

        // 2. Le modèle écrit, un token à la fois.
        while (step.tokens < maxTokens)
        {
            const int64_t start = esp_timer_get_time();

            // Le relevé : les probabilités du modèle, calculées sur une COPIE des scores
            // (softmax : des scores quelconques deviennent des probabilités de somme 1),
            // puis ses trois favoris. Les scores eux-mêmes ne sont pas touchés.
            TokenTrace traced;
            if (trace_ != nullptr)
            {
                traceScratch_.assign(sessionLogits_.begin(), sessionLogits_.end());
                MathOps::Softmax(traceScratch_);
                for (int index = 0; index < static_cast<int>(traceScratch_.size()); index++)
                {
                    // Insertion dans un podium de trois places, la meilleure en tête.
                    TokenCandidate candidate{index, traceScratch_[index]};
                    for (TokenCandidate& place : traced.best)
                    {
                        if (candidate.probability > place.probability)
                        {
                            std::swap(candidate, place);
                        }
                    }
                }
            }

            // La contrainte élimine les tokens interdits à cet endroit, puis on choisit.
            if (sessionConstraint_ != nullptr)
            {
                sessionConstraint_->Apply(sessionLogits_);
            }

            if (trace_ != nullptr)
            {
                // Les tokens encore permis : ceux dont le score n'est pas « moins l'infini ».
                traced.allowed = static_cast<int>(std::count_if(sessionLogits_.begin(), sessionLogits_.end(),
                                                                [](float score) { return std::isfinite(score); }));
            }

            // "->" sur un optional : accès à l'objet qu'il contient.
            const int next = sessionSampler_->Sample(sessionLogits_);
            stats_.generationMicros += esp_timer_get_time() - start;

            // Le token est noté tout de suite ; son temps de calcul sera complété une fois
            // le token relu par le modèle (plus bas). "tracedIndex" : sa place dans le relevé.
            size_t tracedIndex = 0;
            if (trace_ != nullptr)
            {
                traced.token = next;
                traced.probability = traceScratch_[next];
                traced.step = traceStep;
                traced.micros = static_cast<int32_t>(esp_timer_get_time() - start);
                tracedIndex = trace_->size();
                trace_->push_back(traced);
            }

            // BOS : le modèle a terminé. Il n'entre pas dans le contexte.
            if (next == BpeTokenizer::kBosToken)
            {
                stats_.finished = true;
                step.reason = StopReason::EndOfText;
                return step;
            }

            const int previous = sessionTokens_.back();   // back() : le dernier élément
            sessionTokens_.push_back(next);
            step.tokens++;
            stats_.generatedTokens++;
            if (sessionConstraint_ != nullptr)
            {
                sessionConstraint_->Accept(next);
            }

            // <result> : le modèle a fini son appel et passe la main. La balise est dans le
            // contexte ; elle sera lue au prochain SessionGenerate, avec le résultat.
            if (next == resultTagId_)
            {
                step.reason = StopReason::ResultTag;
                return step;
            }

            tokenizer_.AppendToken(previous, next, step.text);
            if (textListener_ != nullptr)
            {
                textListener_->OnStepText(step.text);   // le texte du tour, token après token
            }

            if (cachedTokens_.size() >= seqLen)
            {
                step.reason = StopReason::ContextFull;
                return step;
            }

            // Le token choisi est redonné au modèle : la boucle autorégressive.
            const int64_t forwardStart = esp_timer_get_time();
            sessionLogits_ = transformer_->Forward(next, static_cast<int>(cachedTokens_.size()), /*needLogits*/ true);
            stats_.generationMicros += esp_timer_get_time() - forwardStart;
            if (sessionLogits_.empty())
            {
                step.reason = StopReason::Error;
                return step;
            }

            cachedTokens_.push_back(next);
            stats_.modelCalls++;
            if (trace_ != nullptr)
            {
                (*trace_)[tracedIndex].micros = static_cast<int32_t>(esp_timer_get_time() - start);
            }
            vTaskDelay(1);
        }

        step.reason = StopReason::MaxTokens;
        return step;
    }

} // namespace companion::llm
