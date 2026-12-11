#include "suggest.h"

#include <atomic>
#include <memory>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "kjv/engine.h"

static const char *TAG = "suggest";

namespace {

constexpr size_t kMaxShown = 30;

QueueHandle_t g_queue;  // std::string* (owned by the receiver)
SemaphoreHandle_t g_mutex;
std::vector<ShownSuggestion> g_items;  // newest first
std::atomic<uint32_t> g_version{0};

void publish(const std::vector<kjv::Suggestion> &batch)
{
    xSemaphoreTake(g_mutex, portMAX_DELAY);
    // Keep the batch in spoken order at the front: the first one mentioned
    // is the one shown.
    for (size_t i = batch.size(); i-- > 0;) {
        const kjv::Suggestion &s = batch[i];
        g_items.insert(g_items.begin(), ShownSuggestion{s.id, s.passage.label, s.passage.short_label, s.passage.text,
                                                        kjv::source_name(s.source), s.reason});
    }
    if (g_items.size() > kMaxShown) g_items.resize(kMaxShown);
    xSemaphoreGive(g_mutex);
    g_version++;
}

void engine_task(void *arg)
{
    const auto *data = static_cast<const kjv::BibleData *>(arg);
    auto engine = std::make_unique<kjv::Engine>(*data);
    for (;;) {
        std::string *segment = nullptr;
        if (xQueueReceive(g_queue, &segment, portMAX_DELAY) != pdTRUE) continue;
        const int64_t now_ms = esp_timer_get_time() / 1000;
        const int64_t t0 = esp_timer_get_time();
        const std::vector<kjv::Suggestion> out = engine->add_final(*segment, now_ms);
        const int elapsed_ms = (int)((esp_timer_get_time() - t0) / 1000);
        delete segment;
        for (const kjv::Suggestion &s : out) {
            ESP_LOGI(TAG, "%s [%s: %s] (%d ms)", s.passage.label.c_str(), kjv::source_name(s.source),
                     s.reason.c_str(), elapsed_ms);
        }
        if (out.empty()) {
            ESP_LOGD(TAG, "no suggestion (%d ms)", elapsed_ms);
        } else {
            publish(out);
        }
    }
}

}  // namespace

void suggest_start(const kjv::BibleData &data)
{
    g_mutex = xSemaphoreCreateMutex();
    g_queue = xQueueCreate(16, sizeof(std::string *));
    // Search allocates score maps; plenty of stack, in PSRAM is fine (the
    // task never touches flash-disabling APIs).
    xTaskCreatePinnedToCoreWithCaps(engine_task, "suggest", 16384, const_cast<kjv::BibleData *>(&data), 4,
                                    nullptr, 1, MALLOC_CAP_SPIRAM);
}

void suggest_feed(const std::string &segment)
{
    if (!g_queue) return;
    auto *copy = new std::string(segment);
    if (xQueueSend(g_queue, &copy, 0) != pdTRUE) {
        ESP_LOGW(TAG, "queue full, dropping segment");
        delete copy;
    }
}

uint32_t suggest_version() { return g_version.load(); }

SuggestSnapshot suggest_get()
{
    SuggestSnapshot s;
    if (!g_mutex) return s;
    xSemaphoreTake(g_mutex, portMAX_DELAY);
    s.items = g_items;
    s.version = g_version.load();
    xSemaphoreGive(g_mutex);
    return s;
}
