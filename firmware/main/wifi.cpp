#include "wifi.h"

#include <algorithm>
#include <atomic>
#include <cstring>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "live.h"
#include "lwip/ip4_addr.h"

static const char *TAG = "wifi";

namespace {

constexpr EventBits_t kConnectedBit = BIT0;
constexpr EventBits_t kFailedBit = BIT1;

EventGroupHandle_t g_events;
esp_timer_handle_t g_retry_timer;
esp_netif_t *g_sta;
int g_attempt = 0;
bool g_setup = false;  // setup mode: no automatic (re)connecting
std::atomic<int> g_last_reason{0};
std::atomic<int> g_ap_clients{0};
char g_ip[16];

void retry(void *)
{
    esp_wifi_connect();
}

const char *reason_text(int reason)
{
    if (reason == WIFI_REASON_NO_AP_FOUND) return "Network not found";
    if (reason == WIFI_REASON_AUTH_FAIL || reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
        reason == WIFI_REASON_HANDSHAKE_TIMEOUT) {
        return "Password rejected";
    }
    return nullptr;
}

void on_event(void *, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (!g_setup) {
            live_set_net(NetState::Connecting, "Joining Wi-Fi");
            esp_wifi_connect();
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(g_events, kConnectedBit);
        g_ip[0] = 0;
        const auto *ev = static_cast<wifi_event_sta_disconnected_t *>(data);
        g_last_reason = ev->reason;
        if (g_setup) {
            xEventGroupSetBits(g_events, kFailedBit);
            return;
        }
        // Back off 1s, 2s, 4s ... up to 30s.
        const int delay_s = std::min(30, 1 << std::min(g_attempt, 5));
        g_attempt++;
        ESP_LOGW(TAG, "disconnected (reason %d), retry in %ds", ev->reason, delay_s);
        char msg[48];
        if (const char *why = reason_text(ev->reason)) {
            snprintf(msg, sizeof(msg), "Wi-Fi: %s", why);
        } else {
            snprintf(msg, sizeof(msg), "Wi-Fi lost (reason %d)", ev->reason);
        }
        live_set_net(NetState::Connecting, msg);
        esp_timer_start_once(g_retry_timer, (uint64_t)delay_s * 1000000);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const auto *ev = static_cast<ip_event_got_ip_t *>(data);
        snprintf(g_ip, sizeof(g_ip), IPSTR, IP2STR(&ev->ip_info.ip));
        ESP_LOGI(TAG, "connected, ip %s", g_ip);
        g_attempt = 0;
        if (!g_setup) live_set_net(NetState::Connected, "Wi-Fi connected");
        xEventGroupSetBits(g_events, kConnectedBit);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED) {
        g_ap_clients++;
        ESP_LOGI(TAG, "phone joined the setup network");
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STADISCONNECTED) {
        g_ap_clients = std::max(0, g_ap_clients - 1);
    }
}

void init_common()
{
    g_events = xEventGroupCreate();
    const esp_timer_create_args_t targs = {
        .callback = retry, .arg = nullptr, .dispatch_method = ESP_TIMER_TASK,
        .name = "wifi_retry", .skip_unhandled_events = true};
    ESP_ERROR_CHECK(esp_timer_create(&targs, &g_retry_timer));

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    g_sta = esp_netif_create_default_wifi_sta();

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));  // credentials live in our own NVS
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, nullptr));
}

void set_sta_config(const std::string &ssid, const std::string &password)
{
    wifi_config_t cfg = {};
    strlcpy((char *)cfg.sta.ssid, ssid.c_str(), sizeof(cfg.sta.ssid));
    strlcpy((char *)cfg.sta.password, password.c_str(), sizeof(cfg.sta.password));
    cfg.sta.threshold.authmode = password.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
    cfg.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
}

}  // namespace

void wifi_start(const Settings &s)
{
    init_common();
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    set_sta_config(s.wifi_ssid, s.wifi_password);
    ESP_ERROR_CHECK(esp_wifi_start());
    // USB powered for now: favour latency over power saving.
    esp_wifi_set_ps(WIFI_PS_NONE);
}

bool wifi_wait_connected(uint32_t timeout_ms)
{
    return xEventGroupWaitBits(g_events, kConnectedBit, pdFALSE, pdTRUE, pdMS_TO_TICKS(timeout_ms)) &
           kConnectedBit;
}

bool wifi_connected()
{
    return g_events && (xEventGroupGetBits(g_events) & kConnectedBit);
}

std::string wifi_ip()
{
    return wifi_connected() ? std::string(g_ip) : std::string();
}

void wifi_start_setup_ap(const std::string &ssid, const std::string &password)
{
    g_setup = true;
    init_common();
    esp_netif_t *ap = esp_netif_create_default_wifi_ap();

    // Hand out our own address as the DNS server, so the captive-portal DNS
    // answers every lookup and phones pop up the setup page.
    esp_netif_dhcps_stop(ap);
    esp_netif_dns_info_t dns = {};
    dns.ip.type = ESP_IPADDR_TYPE_V4;
    dns.ip.u_addr.ip4.addr = ipaddr_addr("192.168.4.1");
    esp_netif_set_dns_info(ap, ESP_NETIF_DNS_MAIN, &dns);
    uint8_t offer_dns = 0x02;  // OFFER_DNS
    esp_netif_dhcps_option(ap, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER, &offer_dns, sizeof(offer_dns));
    esp_netif_dhcps_start(ap);

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    wifi_config_t cfg = {};
    strlcpy((char *)cfg.ap.ssid, ssid.c_str(), sizeof(cfg.ap.ssid));
    cfg.ap.ssid_len = ssid.size();
    strlcpy((char *)cfg.ap.password, password.c_str(), sizeof(cfg.ap.password));
    cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
    cfg.ap.max_connection = 2;
    cfg.ap.channel = 6;
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_set_ps(WIFI_PS_NONE);
    ESP_LOGI(TAG, "setup network %s up at 192.168.4.1", ssid.c_str());
}

int wifi_ap_clients()
{
    return g_ap_clients;
}

std::vector<ApInfo> wifi_scan()
{
    std::vector<ApInfo> out;
    wifi_scan_config_t sc = {};
    sc.show_hidden = false;
    if (esp_wifi_scan_start(&sc, true) != ESP_OK) return out;
    uint16_t n = 0;
    esp_wifi_scan_get_ap_num(&n);
    std::vector<wifi_ap_record_t> recs(n);
    if (n && esp_wifi_scan_get_ap_records(&n, recs.data()) != ESP_OK) return out;
    std::sort(recs.begin(), recs.begin() + n, [](const auto &a, const auto &b) { return a.rssi > b.rssi; });
    for (uint16_t i = 0; i < n; i++) {
        const std::string name((const char *)recs[i].ssid);
        if (name.empty()) continue;
        if (std::any_of(out.begin(), out.end(), [&](const ApInfo &a) { return a.ssid == name; })) continue;
        out.push_back({name, recs[i].rssi, recs[i].authmode == WIFI_AUTH_OPEN});
    }
    return out;
}

std::string wifi_try_connect(const std::string &ssid, const std::string &password, uint32_t timeout_ms)
{
    esp_wifi_disconnect();
    xEventGroupClearBits(g_events, kConnectedBit | kFailedBit);
    set_sta_config(ssid, password);
    // A wrong password can fail once or twice transiently; give it 3 tries.
    for (int attempt = 0; attempt < 3; attempt++) {
        xEventGroupClearBits(g_events, kFailedBit);
        esp_wifi_connect();
        const EventBits_t bits = xEventGroupWaitBits(g_events, kConnectedBit | kFailedBit, pdFALSE, pdFALSE,
                                                     pdMS_TO_TICKS(timeout_ms));
        if (bits & kConnectedBit) return "";
        if (!(bits & kFailedBit)) break;  // timed out
    }
    esp_wifi_disconnect();
    const char *why = reason_text(g_last_reason);
    if (why) return why;
    char buf[40];
    snprintf(buf, sizeof(buf), "Couldn't connect (reason %d)", (int)g_last_reason);
    return buf;
}
