// ============================================================================
// ParallelRunner.cpp — Partage d'un calcul entre les deux cœurs
// ============================================================================

#include "ParallelRunner.h"

namespace companion::llm {

    ParallelRunner& ParallelRunner::Instance()
    {
        static ParallelRunner instance;
        return instance;
    }

    bool ParallelRunner::Start(int core)
    {
        if (worker_ != nullptr)
        {
            return true;
        }

        // Même priorité que la tâche du LLM (5).
        // Pile de 16 Ko. Le calcul lui-même en consomme peu, mais la tâche utilise deux
        // coprocesseurs (nombres à virgule et instructions vectorielles), et FreeRTOS range la
        // sauvegarde de leurs registres DANS la pile de la tâche, en partant du bas. Cette
        // sauvegarde n'a lieu que si une autre tâche du même cœur utilise à son tour un
        // coprocesseur : c'est le cas depuis que l'écran (tâche LVGL) vit sur le cœur 0.
        return xTaskCreatePinnedToCore(WorkerLoop, "llm_worker", 16 * 1024, this, 5, &worker_, core) == pdPASS;
    }

    void ParallelRunner::WorkerLoop(void* self)
    {
        auto* runner = static_cast<ParallelRunner*>(self);
        while (true)
        {
            // Dormir jusqu'à ce qu'un travail soit confié (aucun processeur consommé en attendant).
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

            runner->work_(runner->context_, 0);   // la part n° 0

            xTaskNotifyGive(runner->caller_);     // prévenir l'appelant : « j'ai fini »
        }
    }

    void ParallelRunner::Run(Work work, void* context)
    {
        work_ = work;
        context_ = context;
        caller_ = xTaskGetCurrentTaskHandle();

        xTaskNotifyGive(worker_);                 // réveiller l'ouvrière
        work(context, 1);                         // faire sa propre part pendant ce temps
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);  // attendre que l'ouvrière ait fini
    }

} // namespace companion::llm
