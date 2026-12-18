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
#include "freertos/task.h"
#include "live.h"
#include "lwip/ip4_addr.h"

static const char *TAG = "wifi";

namespace {

constexpr EventBits_t kConnectedBit = BIT0;
constexpr EventBits_t kFailedBit = BIT1;

constexpr EventBits_t kDroppedBit = BIT2;  // normal mode: connection lost or attempt failed

EventGroupHandle_t g_events;
esp_netif_t *g_sta;
bool g_setup = false;  // setup mode: no automatic (re)connecting
std::atomic<int> g_last_reason{0};
std::atomic<int> g_ap_clients{0};
char g_ip[16];
char g_ssid[33];  // network being joined / joined

uint32_t g_give_up_ms;
void (*g_on_give_up)();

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
        // Normal mode: the join task takes it from here.
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(g_events, kConnectedBit);
        g_ip[0] = 0;
        const auto *ev = static_cast<wifi_event_sta_disconnected_t *>(data);
        g_last_reason = ev->reason;
        if (g_setup) {
            xEventGroupSetBits(g_events, kFailedBit);
            return;
        }
        ESP_LOGW(TAG, "%s: disconnected (reason %d)", g_ssid, ev->reason);
        xEventGroupSetBits(g_events, kDroppedBit);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const auto *ev = static_cast<ip_event_got_ip_t *>(data);
        snprintf(g_ip, sizeof(g_ip), IPSTR, IP2STR(&ev->ip_info.ip));
        ESP_LOGI(TAG, "connected, ip %s", g_ip);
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
    strlcpy(g_ssid, ssid.c_str(), sizeof(g_ssid));
    wifi_config_t cfg = {};
    strlcpy((char *)cfg.sta.ssid, ssid.c_str(), sizeof(cfg.sta.ssid));
    strlcpy((char *)cfg.sta.password, password.c_str(), sizeof(cfg.sta.password));
    cfg.sta.threshold.authmode = password.empty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA2_PSK;
    cfg.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
}

// Try one network. True once it has an address.
bool join(const WifiNetwork &w)
{
    char msg[64];
    snprintf(msg, sizeof(msg), "Joining %s", w.ssid.c_str());
    live_set_net(NetState::Connecting, msg);
    xEventGroupClearBits(g_events, kConnectedBit | kDroppedBit);
    set_sta_config(w.ssid, w.password);
    esp_wifi_connect();
    const EventBits_t bits =
        xEventGroupWaitBits(g_events, kConnectedBit | kDroppedBit, pdFALSE, pdFALSE, pdMS_TO_TICKS(20000));
    if (bits & kConnectedBit) return true;
    esp_wifi_disconnect();
    const char *why = reason_text(g_last_reason);
    snprintf(msg, sizeof(msg), "%s: %s", w.ssid.c_str(), why ? why : "couldn't join");
    live_set_net(NetState::Connecting, msg);
    ESP_LOGW(TAG, "%s", msg);
    return false;
}

// Saved networks worth trying now: those in range, strongest first. With
// none in range, all of them, most recently used first (a hidden network
// doesn't show in a scan but can still be joined).
// Read fresh each time: networks added or forgotten from the phone count
// without a restart.
std::vector<WifiNetwork> candidates()
{
    const std::vector<WifiNetwork> saved = settings_networks();
    std::vector<WifiNetwork> out;
    for (const ApInfo &ap : wifi_scan()) {  // strongest first
        for (const WifiNetwork &w : saved) {
            if (w.ssid == ap.ssid) out.push_back(w);
        }
    }
    return out.empty() ? saved : out;
}

void join_task(void *)
{
    int64_t offline_since = esp_timer_get_time();
    bool gave_up = false;
    for (;;) {
        if (wifi_connected()) {
            // Stay until the connection drops.
            xEventGroupWaitBits(g_events, kDroppedBit, pdTRUE, pdFALSE, portMAX_DELAY);
            if (wifi_connected()) continue;
            offline_since = esp_timer_get_time();
            live_set_net(NetState::Connecting, "Wi-Fi lost: looking for a saved network");
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        live_set_net(NetState::Connecting, "Looking for Wi-Fi");
        bool joined = false;
        const std::vector<WifiNetwork> list = candidates();
        for (const WifiNetwork &w : list) {
            if ((joined = join(w))) {
                settings_network_used(w.ssid);
                break;
            }
        }
        if (joined) continue;
        if (list.empty()) live_set_net(NetState::Connecting, "No saved Wi-Fi networks");
        if (!gave_up && g_on_give_up && esp_timer_get_time() - offline_since >= (int64_t)g_give_up_ms * 1000) {
            gave_up = true;
            ESP_LOGW(TAG, "no saved network joined for %u s", (unsigned)(g_give_up_ms / 1000));
            g_on_give_up();
        }
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}

}  // namespace

void wifi_start(uint32_t give_up_after_ms, void (*on_give_up)())
{
    g_give_up_ms = give_up_after_ms;
    g_on_give_up = on_give_up;
    init_common();
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());
    // USB powered for now: favour latency over power saving.
    esp_wifi_set_ps(WIFI_PS_NONE);
    ESP_LOGI(TAG, "%u saved network(s)", (unsigned)settings_networks().size());
    // Internal stack: it writes to flash (settings_network_used).
    xTaskCreatePinnedToCore(join_task, "wifi_join", 4096, nullptr, 4, nullptr, 0);
}

std::string wifi_ssid()
{
    return wifi_connected() ? std::string(g_ssid) : std::string();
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
