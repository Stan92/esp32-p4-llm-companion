// ============================================================================
// ParallelRunner.h — Faire travailler les deux cœurs sur un même calcul
// ============================================================================
// L'ESP32-P4 a deux cœurs. Le LLM tourne sur le cœur 1 ; cette classe crée une
// tâche « ouvrière » sur le cœur 0 et lui confie la moitié d'un calcul pendant
// que l'appelant fait l'autre moitié.
//
// Comparaison C# : Parallel.Invoke(a, b) avec deux threads, écrit à la main.
//
// Synchronisation par « notifications de tâche » de FreeRTOS, le mécanisme le
// plus léger : xTaskNotifyGive réveille une tâche, ulTaskNotifyTake l'endort
// jusqu'au réveil. C'est l'équivalent d'un SemaphoreSlim ou d'un AutoResetEvent.
// ============================================================================

#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace companion::llm {

    class ParallelRunner
    {
    public:
        // Le travail à partager : une fonction recevant un contexte et le numéro de la part (0 ou 1).
        // Pointeur de fonction C plutôt que std::function : aucun coût caché dans une boucle chaude.
        using Work = void (*)(void* context, int part);

        // L'unique instance (≈ un singleton). "static" local : créée au premier appel.
        static ParallelRunner& Instance();

        // Crée la tâche ouvrière sur le cœur indiqué. Sans effet si elle existe déjà.
        bool Start(int core);

        // true si la tâche ouvrière existe ET que le partage est activé.
        bool IsEnabled() const { return worker_ != nullptr && enabled_; }

        // Active ou désactive le partage (pour comparer un cœur et deux cœurs).
        void SetEnabled(bool enabled) { enabled_ = enabled; }

        // Exécute work(context, 0) sur la tâche ouvrière et work(context, 1) sur l'appelant,
        // en même temps, et ne revient que lorsque les deux ont fini.
        void Run(Work work, void* context);

    private:
        ParallelRunner() = default;

        static void WorkerLoop(void* self);   // la fonction de la tâche ouvrière

        TaskHandle_t worker_ = nullptr;   // la tâche ouvrière
        TaskHandle_t caller_ = nullptr;   // la tâche à réveiller quand l'ouvrière a fini
        Work work_ = nullptr;
        void* context_ = nullptr;
        bool enabled_ = true;
    };

} // namespace companion::llm
