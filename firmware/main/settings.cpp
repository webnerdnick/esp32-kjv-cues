#include "settings.h"

#include "esp_log.h"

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

static const char *TAG = "settings";

Settings settings_load()
{
    Settings s{KJV_WIFI_SSID, KJV_WIFI_PASSWORD, KJV_SONIOX_API_KEY};
    // Never log secrets; just say what's present.
    ESP_LOGI(TAG, "wifi ssid: %s, soniox key: %s", s.wifi_ssid.empty() ? "(none)" : s.wifi_ssid.c_str(),
             s.soniox_key.empty() ? "missing" : "set");
    return s;
}
