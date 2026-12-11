#include "wifi.h"

#include <algorithm>
#include <cstring>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "live.h"

static const char *TAG = "wifi";

namespace {

constexpr EventBits_t kConnectedBit = BIT0;

EventGroupHandle_t g_events;
esp_timer_handle_t g_retry_timer;
int g_attempt = 0;

void retry(void *)
{
    esp_wifi_connect();
}

void on_event(void *, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        live_set_net(NetState::Connecting, "Joining Wi-Fi");
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(g_events, kConnectedBit);
        const auto *ev = static_cast<wifi_event_sta_disconnected_t *>(data);
        // Back off 1s, 2s, 4s ... up to 30s.
        const int delay_s = std::min(30, 1 << std::min(g_attempt, 5));
        g_attempt++;
        ESP_LOGW(TAG, "disconnected (reason %d), retry in %ds", ev->reason, delay_s);
        char msg[48];
        if (ev->reason == WIFI_REASON_NO_AP_FOUND) {
            snprintf(msg, sizeof(msg), "Wi-Fi network not found");
        } else if (ev->reason == WIFI_REASON_AUTH_FAIL ||
                   ev->reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
                   ev->reason == WIFI_REASON_HANDSHAKE_TIMEOUT) {
            snprintf(msg, sizeof(msg), "Wi-Fi password rejected?");
        } else {
            snprintf(msg, sizeof(msg), "Wi-Fi lost (reason %d)", ev->reason);
        }
        live_set_net(NetState::Connecting, msg);
        esp_timer_start_once(g_retry_timer, (uint64_t)delay_s * 1000000);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const auto *ev = static_cast<ip_event_got_ip_t *>(data);
        ESP_LOGI(TAG, "connected, ip " IPSTR, IP2STR(&ev->ip_info.ip));
        g_attempt = 0;
        live_set_net(NetState::Connected, "Wi-Fi connected");
        xEventGroupSetBits(g_events, kConnectedBit);
    }
}

}  // namespace

void wifi_start(const Settings &s)
{
    g_events = xEventGroupCreate();
    const esp_timer_create_args_t targs = {
        .callback = retry, .arg = nullptr, .dispatch_method = ESP_TIMER_TASK,
        .name = "wifi_retry", .skip_unhandled_events = true};
    ESP_ERROR_CHECK(esp_timer_create(&targs, &g_retry_timer));

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, nullptr));

    wifi_config_t cfg = {};
    strlcpy((char *)cfg.sta.ssid, s.wifi_ssid.c_str(), sizeof(cfg.sta.ssid));
    strlcpy((char *)cfg.sta.password, s.wifi_password.c_str(), sizeof(cfg.sta.password));
    cfg.sta.threshold.authmode = s.wifi_password.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
    cfg.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
    // USB powered for now: favour latency over power saving.
    esp_wifi_set_ps(WIFI_PS_NONE);
}

bool wifi_wait_connected(uint32_t timeout_ms)
{
    return xEventGroupWaitBits(g_events, kConnectedBit, pdFALSE, pdTRUE, pdMS_TO_TICKS(timeout_ms)) &
           kConnectedBit;
}
