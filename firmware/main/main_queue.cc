// SPDX-License-Identifier: MIT
#include "main_queue.h"

#include <memory>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

namespace owui::esp {
namespace {
QueueHandle_t g_queue = nullptr;
}

void MainQueueInit() {
    if (!g_queue) g_queue = xQueueCreate(96, sizeof(std::function<void()>*));
}

bool PostToMain(std::function<void()> fn) {
    auto* job = new std::function<void()>(std::move(fn));
    if (xQueueSend(g_queue, &job, pdMS_TO_TICKS(50)) != pdTRUE) {
        delete job;
        return false;
    }
    return true;
}

bool RunOnMain(std::function<void()> fn, uint32_t timeout_ms) {
    struct Sync {
        SemaphoreHandle_t done = xSemaphoreCreateBinary();
        ~Sync() { vSemaphoreDelete(done); }
    };
    auto sync = std::make_shared<Sync>();
    bool posted = PostToMain([sync, fn = std::move(fn)] {
        fn();
        xSemaphoreGive(sync->done);
    });
    return posted && xSemaphoreTake(sync->done, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void DrainMain(uint32_t wait_ms) {
    std::function<void()>* job = nullptr;
    TickType_t wait = pdMS_TO_TICKS(wait_ms);
    while (xQueueReceive(g_queue, &job, wait) == pdTRUE) {
        (*job)();
        delete job;
        wait = 0;
    }
}

}  // namespace owui::esp
