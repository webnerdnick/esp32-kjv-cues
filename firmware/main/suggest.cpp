#include "suggest.h"

#include "transcript.h"

#include <atomic>
#include <memory>

#include "claude.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "kjv/engine.h"
#include "settings.h"

static const char *TAG = "suggest";

namespace {

constexpr size_t kMaxShown = 30;

QueueHandle_t g_queue;        // std::string* (owned by the receiver)
QueueHandle_t g_claude_queue; // kjv::ClaudeAsk* (owned by the receiver)
SemaphoreHandle_t g_mutex;    // g_items
SemaphoreHandle_t g_engine_mu;
std::unique_ptr<kjv::Engine> g_engine;
std::string g_key;
std::atomic<ClaudeState> g_claude{ClaudeState::NoKey};
std::vector<ShownSuggestion> g_items;  // newest first
std::atomic<uint32_t> g_version{0};

int64_t now_ms()
{
    return esp_timer_get_time() / 1000;
}

void log_suggestions(const std::vector<kjv::Suggestion> &out, int elapsed_ms)
{
    for (const kjv::Suggestion &s : out) {
        ESP_LOGI(TAG, "%s [%s: %s] (%d ms)", s.passage.label.c_str(), kjv::source_name(s.source), s.reason.c_str(),
                 elapsed_ms);
    }
}

void publish(const std::vector<kjv::Suggestion> &batch)
{
    if (batch.empty()) return;
    xSemaphoreTake(g_mutex, portMAX_DELAY);
    // Keep the batch in order at the front: the first one is shown.
    for (size_t i = batch.size(); i-- > 0;) {
        const kjv::Suggestion &s = batch[i];
        g_items.insert(g_items.begin(), ShownSuggestion{s.id, s.passage.label, s.passage.short_label, s.passage.text,
                                                        kjv::source_name(s.source), s.reason});
    }
    if (g_items.size() > kMaxShown) g_items.resize(kMaxShown);
    xSemaphoreGive(g_mutex);
    g_version++;
    for (const kjv::Suggestion &s : batch) {
        const std::string src = kjv::source_name(s.source);
        transcript_verse(s.passage.label, src == "claude" ? "Claude: " + s.reason : s.reason, s.passage.text);
    }
}

void engine_task(void *)
{
    for (;;) {
        std::string *segment = nullptr;
        if (xQueueReceive(g_queue, &segment, portMAX_DELAY) != pdTRUE) continue;
        const int64_t t0 = esp_timer_get_time();
        std::optional<kjv::ClaudeAsk> ask;
        xSemaphoreTake(g_engine_mu, portMAX_DELAY);
        const std::vector<kjv::Suggestion> out = g_engine->add_final(*segment, now_ms(), &ask);
        xSemaphoreGive(g_engine_mu);
        delete segment;
        log_suggestions(out, (int)((esp_timer_get_time() - t0) / 1000));
        publish(out);
        if (ask) {
            auto *copy = new kjv::ClaudeAsk(std::move(*ask));
            if (xQueueSend(g_claude_queue, &copy, 0) != pdTRUE) {
                delete copy;
                xSemaphoreTake(g_engine_mu, portMAX_DELAY);
                g_engine->claude_failed(now_ms());
                xSemaphoreGive(g_engine_mu);
            }
        }
    }
}

void claude_task(void *)
{
    for (;;) {
        kjv::ClaudeAsk *ask = nullptr;
        if (xQueueReceive(g_claude_queue, &ask, portMAX_DELAY) != pdTRUE) continue;
        const int64_t t0 = esp_timer_get_time();
        std::vector<kjv::ClaudePick> picks;
        const ClaudeResult r = claude_suggest(g_key, *ask, &picks);
        delete ask;
        const int elapsed_ms = (int)((esp_timer_get_time() - t0) / 1000);

        std::vector<kjv::Suggestion> out;
        xSemaphoreTake(g_engine_mu, portMAX_DELAY);
        if (r == ClaudeResult::Ok) {
            out = g_engine->claude_done(picks, now_ms());
        } else {
            g_engine->claude_failed(now_ms());
            if (r == ClaudeResult::KeyRejected) {
                // Don't keep spending requests on a bad key: offline until
                // the switch is flipped or the key is changed.
                g_engine->set_claude(false);
                g_claude = ClaudeState::KeyRejected;
            }
        }
        xSemaphoreGive(g_engine_mu);
        if (r == ClaudeResult::Ok) {
            ESP_LOGI(TAG, "claude: %u picked, %u shown (%d ms)", (unsigned)picks.size(), (unsigned)out.size(),
                     elapsed_ms);
        }
        log_suggestions(out, elapsed_ms);
        publish(out);
    }
}

}  // namespace

void suggest_start(const kjv::BibleData &data, const std::string &anthropic_key)
{
    g_mutex = xSemaphoreCreateMutex();
    g_engine_mu = xSemaphoreCreateMutex();
    g_queue = xQueueCreate(16, sizeof(std::string *));
    g_claude_queue = xQueueCreate(1, sizeof(kjv::ClaudeAsk *));
    g_engine = std::make_unique<kjv::Engine>(data);
    g_key = anthropic_key;
    if (!g_key.empty()) {
        const bool on = settings_claude();
        g_engine->set_claude(on);
        g_claude = on ? ClaudeState::On : ClaudeState::Off;
        // TLS + JSON: a large stack; PSRAM is fine (no flash access).
        xTaskCreatePinnedToCoreWithCaps(claude_task, "claude", 12288, nullptr, 3, nullptr, 1, MALLOC_CAP_SPIRAM);
    }
    // Search allocates score maps; plenty of stack, in PSRAM is fine.
    xTaskCreatePinnedToCoreWithCaps(engine_task, "suggest", 16384, nullptr, 4, nullptr, 1, MALLOC_CAP_SPIRAM);
}

ClaudeState suggest_claude_state()
{
    return g_claude;
}

void suggest_set_claude(bool on)
{
    settings_set_claude(on);
    if (g_key.empty() || !g_engine) return;
    xSemaphoreTake(g_engine_mu, portMAX_DELAY);
    g_engine->set_claude(on);
    xSemaphoreGive(g_engine_mu);
    g_claude = on ? ClaudeState::On : ClaudeState::Off;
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
