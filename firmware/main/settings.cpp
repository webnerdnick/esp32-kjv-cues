#include "settings.h"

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

Settings settings_load()
{
    nvs_handle_t h;
    bool reset = false;
    if (nvs_open(kNamespace, NVS_READONLY, &h) == ESP_OK) {
        Settings s{get_str(h, "ssid"), get_str(h, "pass"), get_str(h, "soniox"), get_str(h, "anthropic")};
        uint8_t flag = 0;
        reset = nvs_get_u8(h, "reset", &flag) == ESP_OK && flag;
        nvs_close(h);
        if (!s.wifi_ssid.empty()) {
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
    bool ok = nvs_set_str(h, "ssid", s.wifi_ssid.c_str()) == ESP_OK &&
              nvs_set_str(h, "pass", s.wifi_password.c_str()) == ESP_OK &&
              nvs_set_str(h, "soniox", s.soniox_key.c_str()) == ESP_OK &&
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
