#include "live.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace {

constexpr size_t kMaxFinalChars = 800;

SemaphoreHandle_t g_mutex;
LiveSnapshot g_state;

struct Lock {
    Lock() { xSemaphoreTake(g_mutex, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(g_mutex); }
};

}  // namespace

void live_init()
{
    g_mutex = xSemaphoreCreateMutex();
}

void live_set_net(NetState s, const char *detail)
{
    Lock l;
    g_state.net = s;
    if (detail) {
        g_state.detail = detail;
    }
}

void live_set_stt(SttState s, const char *detail)
{
    Lock l;
    g_state.stt = s;
    if (detail) {
        g_state.detail = detail;
    }
}

void live_set_level(float db)
{
    Lock l;
    g_state.level_db = db;
}

void live_set_listening(bool on)
{
    Lock l;
    g_state.listening = on;
}

void live_append_final(const std::string &text)
{
    if (text.empty()) {
        return;
    }
    Lock l;
    g_state.final_text += text;
    if (g_state.final_text.size() > kMaxFinalChars) {
        // Trim from the front at a word boundary.
        size_t cut = g_state.final_text.size() - kMaxFinalChars;
        const size_t space = g_state.final_text.find(' ', cut);
        g_state.final_text.erase(0, space == std::string::npos ? cut : space + 1);
    }
    g_state.text_version++;
}

void live_set_interim(const std::string &text)
{
    Lock l;
    if (text != g_state.interim_text) {
        g_state.interim_text = text;
        g_state.text_version++;
    }
}

LiveSnapshot live_get()
{
    Lock l;
    return g_state;
}
