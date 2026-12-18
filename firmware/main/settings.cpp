#include "settings.h"

#include <algorithm>

#include "esp_log.h"
#include "nvs.h"

#if __has_include("secrets.h")
#include "secrets.h"
#endif

#ifndef KJV_WIFI_SSID
#define KJV_WIFI_SSID ""
#endif
#ifndef KJV_WIFI_PASSWORD
#define KJV_WIFI_PASSWORD ""
#endif
#ifndef KJV_SONIOX_API_KEY
#define KJV_SONIOX_API_KEY ""
#endif
#ifndef KJV_ANTHROPIC_API_KEY
#define KJV_ANTHROPIC_API_KEY ""
#endif

static const char *TAG = "settings";

namespace {

constexpr const char *kNamespace = "cfg";

std::string get_str(nvs_handle_t h, const char *key)
{
    size_t len = 0;
    if (nvs_get_str(h, key, nullptr, &len) != ESP_OK || len == 0) return {};
    std::string s(len, '\0');
    if (nvs_get_str(h, key, s.data(), &len) != ESP_OK) return {};
    s.resize(len - 1);  // drop the terminator
    return s;
}

void log_settings(const Settings &s, const char *source)
{
    // Never log secrets; just say what's present.
    ESP_LOGI(TAG, "%s: wifi ssid: %s, soniox key: %s, anthropic key: %s", source,
             s.wifi_ssid.empty() ? "(none)" : s.wifi_ssid.c_str(), s.soniox_key.empty() ? "missing" : "set",
             s.anthropic_key.empty() ? "none" : "set");
}

}  // namespace

// ---- saved networks: "wn" = count, "ws0".."ws4" names, "wp0".."wp4" passwords --------

namespace {

std::vector<WifiNetwork> read_networks(nvs_handle_t h)
{
    std::vector<WifiNetwork> out;
    uint8_t n = 0;
    nvs_get_u8(h, "wn", &n);
    for (int i = 0; i < n && i < kMaxNetworks; i++) {
        char ks[4] = {'w', 's', (char)('0' + i), 0}, kp[4] = {'w', 'p', (char)('0' + i), 0};
        WifiNetwork w{get_str(h, ks), get_str(h, kp)};
        if (!w.ssid.empty()) out.push_back(std::move(w));
    }
    return out;
}

bool write_networks(nvs_handle_t h, const std::vector<WifiNetwork> &list)
{
    bool ok = true;
    for (int i = 0; i < kMaxNetworks; i++) {
        char ks[4] = {'w', 's', (char)('0' + i), 0}, kp[4] = {'w', 'p', (char)('0' + i), 0};
        if (i < (int)list.size()) {
            ok = ok && nvs_set_str(h, ks, list[i].ssid.c_str()) == ESP_OK &&
                 nvs_set_str(h, kp, list[i].password.c_str()) == ESP_OK;
        } else {
            nvs_erase_key(h, ks);
            nvs_erase_key(h, kp);
        }
    }
    ok = ok && nvs_set_u8(h, "wn", (uint8_t)list.size()) == ESP_OK;
    // The single network saved by older versions now lives in the list.
    nvs_erase_key(h, "ssid");
    nvs_erase_key(h, "pass");
    return ok;
}

// Saved networks, plus the one older versions kept on its own.
std::vector<WifiNetwork> load_networks(nvs_handle_t h)
{
    std::vector<WifiNetwork> list = read_networks(h);
    const std::string old = get_str(h, "ssid");
    if (list.empty() && !old.empty()) list.push_back({old, get_str(h, "pass")});
    return list;
}

void upsert(std::vector<WifiNetwork> &list, const std::string &ssid, const std::string &password)
{
    list.erase(std::remove_if(list.begin(), list.end(), [&](const WifiNetwork &w) { return w.ssid == ssid; }),
               list.end());
    list.insert(list.begin(), WifiNetwork{ssid, password});
    if ((int)list.size() > kMaxNetworks) list.resize(kMaxNetworks);
}

// Change the saved list in place (read, edit, write, commit).
template <typename F> bool edit_networks(F edit)
{
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return false;
    std::vector<WifiNetwork> list = load_networks(h);
    edit(list);
    bool ok = write_networks(h, list);
    nvs_erase_key(h, "reset");
    ok = ok && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    return ok;
}

}  // namespace

std::vector<WifiNetwork> settings_networks()
{
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READONLY, &h) == ESP_OK) {
        std::vector<WifiNetwork> list = load_networks(h);
        std::string soniox = get_str(h, "soniox");
        uint8_t flag = 0;
        const bool reset = nvs_get_u8(h, "reset", &flag) == ESP_OK && flag;
        nvs_close(h);
        if (!list.empty() || !soniox.empty() || reset) return list;
    }
    // Nothing saved on the device yet: the secrets.h default, if any.
    if (*KJV_WIFI_SSID) return {{KJV_WIFI_SSID, KJV_WIFI_PASSWORD}};
    return {};
}

bool settings_add_network(const std::string &ssid, const std::string &password)
{
    const bool ok = edit_networks([&](std::vector<WifiNetwork> &list) { upsert(list, ssid, password); });
    ESP_LOGI(TAG, "wifi network %s %s", ssid.c_str(), ok ? "saved" : "save FAILED");
    return ok;
}

bool settings_forget_network(const std::string &ssid)
{
    const bool ok = edit_networks([&](std::vector<WifiNetwork> &list) {
        list.erase(std::remove_if(list.begin(), list.end(), [&](const WifiNetwork &w) { return w.ssid == ssid; }),
                   list.end());
    });
    ESP_LOGI(TAG, "wifi network %s %s", ssid.c_str(), ok ? "forgotten" : "forget FAILED");
    return ok;
}

void settings_network_used(const std::string &ssid)
{
    const std::vector<WifiNetwork> list = settings_networks();
    if (list.empty() || list.front().ssid == ssid) return;  // already first: no flash write
    for (const WifiNetwork &w : list) {
        if (w.ssid == ssid) {
            const std::string password = w.password;
            edit_networks([&](std::vector<WifiNetwork> &l) { upsert(l, ssid, password); });
            return;
        }
    }
}

Settings settings_load()
{
    nvs_handle_t h;
    bool reset = false;
    if (nvs_open(kNamespace, NVS_READONLY, &h) == ESP_OK) {
        const std::vector<WifiNetwork> list = load_networks(h);
        Settings s{list.empty() ? "" : list[0].ssid, list.empty() ? "" : list[0].password, get_str(h, "soniox"),
                   get_str(h, "anthropic")};
        uint8_t flag = 0;
        reset = nvs_get_u8(h, "reset", &flag) == ESP_OK && flag;
        nvs_close(h);
        if (!list.empty() || !s.soniox_key.empty()) {
            log_settings(s, "saved");
            return s;
        }
    }
    if (reset) {
        log_settings({}, "reset");
        return {};
    }
    Settings s{KJV_WIFI_SSID, KJV_WIFI_PASSWORD, KJV_SONIOX_API_KEY, KJV_ANTHROPIC_API_KEY};
    log_settings(s, "built-in");
    return s;
}

bool settings_save(const Settings &s)
{
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return false;
    std::vector<WifiNetwork> list = load_networks(h);
    if (!s.wifi_ssid.empty()) upsert(list, s.wifi_ssid, s.wifi_password);
    bool ok = write_networks(h, list) && nvs_set_str(h, "soniox", s.soniox_key.c_str()) == ESP_OK &&
              nvs_set_str(h, "anthropic", s.anthropic_key.c_str()) == ESP_OK;
    nvs_erase_key(h, "reset");
    ok = ok && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    log_settings(s, ok ? "saved" : "save FAILED");
    return ok;
}

void settings_reset()
{
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_erase_all(h);
    nvs_set_u8(h, "reset", 1);
    nvs_commit(h);
    nvs_close(h);
    ESP_LOGI(TAG, "settings reset");
}

std::string settings_key_hint(const std::string &key)
{
    if (key.empty()) return "not set";
    if (key.size() <= 8) return "set";
    return "..." + key.substr(key.size() - 4);
}

void settings_request_setup()
{
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "setup", 1);
    nvs_commit(h);
    nvs_close(h);
}

bool settings_take_setup_request()
{
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return false;
    uint8_t flag = 0;
    const bool set = nvs_get_u8(h, "setup", &flag) == ESP_OK && flag;
    if (set) {
        nvs_erase_key(h, "setup");
        nvs_commit(h);
    }
    nvs_close(h);
    return set;
}

bool settings_screen_sleep()
{
    nvs_handle_t h;
    uint8_t on = 1;  // default on: saves the AMOLED from static images
    if (nvs_open("prefs", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, "sleep", &on);
        nvs_close(h);
    }
    return on;
}

void settings_set_screen_sleep(bool on)
{
    nvs_handle_t h;
    if (nvs_open("prefs", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "sleep", on ? 1 : 0);
    nvs_commit(h);
    nvs_close(h);
    ESP_LOGI(TAG, "screen sleep %s", on ? "on" : "off");
}

bool settings_claude()
{
    nvs_handle_t h;
    uint8_t on = 1;  // on once a key is added; the switch turns it off
    if (nvs_open("prefs", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, "claude", &on);
        nvs_close(h);
    }
    return on;
}

void settings_set_claude(bool on)
{
    nvs_handle_t h;
    if (nvs_open("prefs", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "claude", on ? 1 : 0);
    nvs_commit(h);
    nvs_close(h);
    ESP_LOGI(TAG, "claude suggestions %s", on ? "on" : "off");
}

bool settings_silence_pause()
{
    nvs_handle_t h;
    uint8_t on = 1;  // default on: saves transcription time
    if (nvs_open("prefs", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, "silence", &on);
        nvs_close(h);
    }
    return on;
}

void settings_set_silence_pause(bool on)
{
    nvs_handle_t h;
    if (nvs_open("prefs", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "silence", on ? 1 : 0);
    nvs_commit(h);
    nvs_close(h);
    ESP_LOGI(TAG, "pause on silence %s", on ? "on" : "off");
}

bool settings_transcripts()
{
    nvs_handle_t h;
    uint8_t on = 0;  // off by default: a transcript is private
    if (nvs_open("prefs", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u8(h, "transcript", &on);
        nvs_close(h);
    }
    return on;
}

void settings_set_transcripts(bool on)
{
    nvs_handle_t h;
    if (nvs_open("prefs", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "transcript", on ? 1 : 0);
    nvs_commit(h);
    nvs_close(h);
    ESP_LOGI(TAG, "transcripts %s", on ? "on" : "off");
}

namespace {

std::string prefs_str(const char *key)
{
    nvs_handle_t h;
    std::string out;
    if (nvs_open("prefs", NVS_READONLY, &h) != ESP_OK) return out;
    size_t len = 0;
    if (nvs_get_str(h, key, nullptr, &len) == ESP_OK && len > 1) {
        out.resize(len);
        nvs_get_str(h, key, out.data(), &len);
        out.resize(len - 1);
    }
    nvs_close(h);
    return out;
}

}  // namespace

std::string settings_tz()
{
    return prefs_str("tz");
}

std::string settings_tz_name()
{
    return prefs_str("tzname");
}

void settings_set_tz(const std::string &posix, const std::string &name)
{
    nvs_handle_t h;
    if (nvs_open("prefs", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, "tz", posix.c_str());
    nvs_set_str(h, "tzname", name.c_str());
    nvs_commit(h);
    nvs_close(h);
    ESP_LOGI(TAG, "time zone %s (%s)", name.c_str(), posix.c_str());
}
