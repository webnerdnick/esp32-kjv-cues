#include "screen_sleep.h"

#include <atomic>

#include "display.h"
#include "esp_log.h"
#include "live.h"
#include "lvgl.h"
#include "portal.h"
#include "settings.h"

static const char *TAG = "sleep";

namespace {

std::atomic<bool> g_enabled{false};
std::atomic<bool> g_asleep{false};

void check(lv_timer_t *)
{
    // Listening or an open settings page count as activity, so the
    // countdown starts when they end, not when the screen was last touched.
    if (live_get().listening || portal_info().mode != PortalMode::Off) {
        lv_display_trigger_activity(nullptr);
        return;
    }
    if (g_enabled && !g_asleep && lv_display_get_inactive_time(nullptr) >= (uint32_t)kSleepAfterMs) {
        ESP_LOGI(TAG, "screen off (idle %d min)", kSleepAfterMs / 60000);
        g_asleep = true;
        display_set_on(false);
    }
}

}  // namespace

void screen_sleep_start()
{
    g_enabled = settings_screen_sleep();
    lv_timer_create(check, 1000, nullptr);
}

void screen_sleep_set_enabled(bool on)
{
    g_enabled = on;
    settings_set_screen_sleep(on);
    lv_display_trigger_activity(nullptr);
}

bool screen_sleep_enabled()
{
    return g_enabled;
}

bool screen_asleep()
{
    return g_asleep;
}

bool screen_wake()
{
    lv_display_trigger_activity(nullptr);
    if (!g_asleep) return false;
    ESP_LOGI(TAG, "screen on");
    g_asleep = false;
    display_set_on(true);
    return true;
}
