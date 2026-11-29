#include "lua_task.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define TAG "lua_task"

namespace lua_task {

namespace {

constexpr uint32_t kStackBytes = 48 * 1024;

struct Message {
    bool done;                         // the job finished
    const std::function<void()>* fn;   // else: run this on the main task
};

TaskHandle_t g_task = nullptr;
SemaphoreHandle_t g_start = nullptr;   // a job for the Lua task
SemaphoreHandle_t g_back = nullptr;    // the main task did what OnMain asked
QueueHandle_t g_to_main = nullptr;
const std::function<void()>* g_job = nullptr;

void Loop(void*) {
    for (;;) {
        xSemaphoreTake(g_start, portMAX_DELAY);
        (*g_job)();
        Message m{true, nullptr};
        xQueueSend(g_to_main, &m, portMAX_DELAY);
    }
}

bool Ensure() {
    if (g_task) return true;
    g_start = xSemaphoreCreateBinary();
    g_back = xSemaphoreCreateBinary();
    g_to_main = xQueueCreate(2, sizeof(Message));
    // Same priority as the main task: they never run Lua at the same time anyway.
    if (xTaskCreatePinnedToCoreWithCaps(Loop, "lua", kStackBytes, nullptr, uxTaskPriorityGet(nullptr), &g_task,
                                        tskNO_AFFINITY, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        ESP_LOGE(TAG, "no Lua task (PSRAM stack): running on the caller's stack");
        g_task = nullptr;
        return false;
    }
    return true;
}

} // namespace

void Run(const std::function<void()>& fn) {
    if ((g_task && xTaskGetCurrentTaskHandle() == g_task) || !Ensure()) {
        fn();
        return;
    }
    g_job = &fn;
    xSemaphoreGive(g_start);
    for (;;) {
        Message m;
        xQueueReceive(g_to_main, &m, portMAX_DELAY);
        if (m.done) break;
        (*m.fn)();
        xSemaphoreGive(g_back);
    }
    g_job = nullptr;
}

void OnMain(const std::function<void()>& fn) {
    if (!g_task || xTaskGetCurrentTaskHandle() != g_task) {
        fn();
        return;
    }
    Message m{false, &fn};
    xQueueSend(g_to_main, &m, portMAX_DELAY);
    xSemaphoreTake(g_back, portMAX_DELAY);
}

void Yield() { vTaskDelay(1); }

} // namespace lua_task
