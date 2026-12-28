#include "display_link.h"

#include <atomic>
#include <cstring>
#include <mutex>

#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "link_proto.h"
#include "link_transport.h"
#include "live.h"
#include "nvs.h"
#include "sdkconfig.h"
#include "soniox.h"

static const char *TAG = "display_link";

namespace {

#if CONFIG_KJV_BOARD_AMOLED_2_06
constexpr const char *kBoard = "2.06";
#else
constexpr const char *kBoard = "1.8";
#endif

QueueHandle_t g_segments;  // std::string* (owned by the receiver)
bool g_started = false;

std::mutex g_mu;
bool g_enabled = false;    // guarded by g_mu
bool g_paired = false;     // guarded by g_mu
kjvlink::Peer g_display;   // guarded by g_mu; mac saved in NVS
std::atomic<int64_t> g_heard_at{0};
uint32_t g_next_segment;
uint32_t g_saved_ip = 0;  // the display's last address (NVS), to call it directly

void save_ip(uint32_t ip)
{
    if (!ip || ip == g_saved_ip) return;
    g_saved_ip = ip;
    nvs_handle_t h;
    if (nvs_open("prefs", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u32(h, "link7ip", ip);
    nvs_commit(h);
    nvs_close(h);
}

std::string probe(kjvlink::Via via)
{
    return kjvlink::encode_probe(via);
}

void load()
{
    nvs_handle_t h;
    if (nvs_open("prefs", NVS_READONLY, &h) != ESP_OK) return;
    uint8_t on = 0;
    nvs_get_u8(h, "link7", &on);
    size_t len = sizeof(g_display.mac);
    g_paired = nvs_get_blob(h, "link7mac", g_display.mac, &len) == ESP_OK && len == sizeof(g_display.mac);
    g_enabled = on != 0;
    nvs_get_u32(h, "link7ip", &g_saved_ip);
    nvs_close(h);
}

void save()
{
    nvs_handle_t h;
    if (nvs_open("prefs", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "link7", g_enabled ? 1 : 0);
    if (g_paired) {
        nvs_set_blob(h, "link7mac", g_display.mac, sizeof(g_display.mac));
    } else {
        nvs_erase_key(h, "link7mac");
    }
    nvs_commit(h);
    nvs_close(h);
}

void handle(const kjvlink::Packet &p)
{
    uint8_t mac[6];
    kjvlink::Reader r(p.data, p.len);
    const uint8_t type = r.header(mac);
    if (type != (uint8_t)kjvlink::Type::Hello && type != (uint8_t)kjvlink::Type::Command) return;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (!g_enabled) return;
        if (!g_paired) {
            // The first display heard is ours from now on.
            g_display = {};
            memcpy(g_display.mac, mac, 6);
            g_paired = true;
            save();
            ESP_LOGI(TAG, "paired with display %02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3],
                     mac[4], mac[5]);
        }
        if (memcmp(g_display.mac, mac, 6) != 0) return;  // someone else's display
        kjvlink::transport_heard(g_display, p);
        if (p.ip) save_ip(p.ip);
    }
    if (!display_link_connected() && type == (uint8_t)kjvlink::Type::Hello) {
        uint8_t via = 0;
        r.u8(&via);
        ESP_LOGI(TAG, "display %02x%02x%02x found by %s", mac[3], mac[4], mac[5], kjvlink::via_name(via));
    }
    g_heard_at = kjvlink::now_ms();
    if (type == (uint8_t)kjvlink::Type::Command) {
        uint8_t on;
        if (!r.u8(&on)) return;
        ESP_LOGI(TAG, "display says %s", on ? "Listen" : "Stop");
        soniox_set_listening(on != 0);
    }
}

// The paired display, if it's switched on and has been heard lately.
bool target(kjvlink::Peer *peer)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if (!g_enabled || !g_paired || !display_link_connected()) return false;
    *peer = g_display;
    return true;
}

void link_task(void *)
{
    std::string last_state;
    int64_t last_sent = 0;
    int64_t last_probe = 0;
    kjvlink::Sweep sweep;
    for (;;) {
        kjvlink::Packet *p = nullptr;
        if (xQueueReceive(kjvlink::g_rx_queue, &p, pdMS_TO_TICKS(100)) == pdTRUE) {
            handle(*p);
            free(p);
        }
        kjvlink::Peer peer;
        const bool connected = target(&peer);

        // Not linked yet: ask for a display every way there is.
        if (!connected && display_link_enabled()) {
            const int64_t now = kjvlink::now_ms();
            if (now - last_probe >= kjvlink::kHelloEveryMs) {
                last_probe = now;
                kjvlink::transport_announce(probe);
                if (g_saved_ip) kjvlink::udp_send(g_saved_ip, probe(kjvlink::Via::Remembered));
            }
            kjvlink::transport_sweep(sweep, probe);
        }

        std::string *segment = nullptr;
        while (xQueueReceive(g_segments, &segment, 0) == pdTRUE) {
            // Each sentence twice; the display drops the copy by its id.
            // With no display in range a sentence is dropped: the display
            // only acts on what's current anyway.
            if (connected) {
                const std::string bytes = kjvlink::encode_segment(g_next_segment, *segment);
                kjvlink::transport_send(peer, bytes);
                kjvlink::transport_send(peer, bytes);
            }
            g_next_segment++;
            delete segment;
        }
        if (!connected) {
            last_state.clear();
            continue;
        }

        const LiveSnapshot s = live_get();
        kjvlink::State st;
        st.listening = s.listening;
        st.stt = (uint8_t)s.stt;
        st.net = (uint8_t)s.net;
        st.level_db = (int8_t)(s.level_db < -90 ? -90 : s.level_db > 0 ? 0 : s.level_db);
        st.board = kBoard;
        st.detail = s.detail;
        st.final_tail = s.final_text;
        st.interim = s.interim_text;
        std::string bytes = kjvlink::encode_state(st);
        // The level changes every chunk; send for it at most 5x a second.
        const int64_t now = kjvlink::now_ms();
        if ((bytes != last_state && now - last_sent >= 200) || now - last_sent >= kjvlink::kStateEveryMs) {
            kjvlink::transport_send(peer, bytes);
            last_state = std::move(bytes);
            last_sent = now;
        }
    }
}

}  // namespace

void display_link_start()
{
    {
        std::lock_guard<std::mutex> lock(g_mu);
        load();
    }
    g_next_segment = esp_random();  // a restart never repeats the display's last id
    g_segments = xQueueCreate(8, sizeof(std::string *));
    if (!kjvlink::transport_start(TAG)) return;
    g_started = true;
    // Internal-RAM stack: it writes NVS (pairing), which a PSRAM stack can't.
    xTaskCreatePinnedToCore(link_task, "display_link", 4096, nullptr, 5, nullptr, 0);
    ESP_LOGI(TAG, "send to 7\" display: %s", g_enabled ? "on" : "off");
}

bool display_link_enabled()
{
    std::lock_guard<std::mutex> lock(g_mu);
    return g_enabled;
}

void display_link_set_enabled(bool on)
{
    std::lock_guard<std::mutex> lock(g_mu);
    if (on && !g_enabled) g_paired = false;  // switching on pairs afresh
    g_enabled = on;
    g_heard_at = 0;
    save();
    ESP_LOGI(TAG, "send to 7\" display %s", on ? "on: looking for one" : "off");
}

bool display_link_connected()
{
    const int64_t at = g_heard_at;
    return at != 0 && kjvlink::now_ms() - at < kjvlink::kPeerTimeoutMs;
}

std::string display_link_status()
{
    std::lock_guard<std::mutex> lock(g_mu);
    if (!g_enabled) return "Shows verses on a 7\" display";
    if (!g_started) return "Needs Wi-Fi";
    if (!g_paired) return "Looking for a 7\" display...";
    char id[8];
    snprintf(id, sizeof(id), "%02x%02x%02x", g_display.mac[3], g_display.mac[4], g_display.mac[5]);
    if (display_link_connected()) return std::string("Linked: 7\" display (") + id + ")";
    return std::string("Display (") + id + ") not in range";
}

void display_link_segment(const std::string &text)
{
    if (!g_segments || !display_link_enabled()) return;
    auto *copy = new std::string(text);
    if (xQueueSend(g_segments, &copy, 0) != pdTRUE) delete copy;
}
