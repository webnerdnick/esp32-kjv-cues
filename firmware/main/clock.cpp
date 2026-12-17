#include "clock.h"

#include <cstdlib>
#include <ctime>

#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "settings.h"

static const char *TAG = "clock";

namespace {

bool g_started = false;

void apply_tz(const std::string &posix)
{
    setenv("TZ", posix.empty() ? "UTC0" : posix.c_str(), 1);
    tzset();
}

bool valid_tz(const std::string &s)
{
    if (s.empty() || s.size() > 60) return false;
    for (char c : s) {
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                        c == '+' || c == '-' || c == ':' || c == ',' || c == '.' || c == '/' || c == '<' ||
                        c == '>';
        if (!ok) return false;
    }
    return true;
}

}  // namespace

void clock_start()
{
    apply_tz(settings_tz());
    if (g_started) return;
    g_started = true;
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    if (esp_netif_sntp_init(&cfg) != ESP_OK) {
        ESP_LOGW(TAG, "SNTP init failed");
    }
}

bool clock_valid()
{
    const time_t now = time(nullptr);
    tm t;
    localtime_r(&now, &t);
    return t.tm_year + 1900 >= 2025;
}

bool clock_set_tz(const std::string &posix, const std::string &name)
{
    if (!valid_tz(posix) || name.size() > 48) return false;
    if (posix == settings_tz() && name == settings_tz_name()) return true;
    settings_set_tz(posix, name);
    apply_tz(posix);
    return true;
}
