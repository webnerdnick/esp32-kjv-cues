// KJV Cues firmware: microphone -> Soniox -> suggestion engine -> verse on screen.
//
// Boot: reset/scan the board, start the display, load (or run) touch
// calibration, then show the live screen. Audio runs immediately so the
// level meter works offline; Soniox starts once Wi-Fi is up.

#include "audio.h"
#include "bible.h"
#include "board.h"
#include "button.h"
#include "display.h"
#include "bsp/esp-bsp.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "live.h"
#include "nvs_flash.h"
#include "settings.h"
#include "soniox.h"
#include "suggest.h"
#include "touch_cal.h"
#include "ui_live.h"
#include "wifi.h"

static const char *TAG = "kjv";

namespace {

void init_nvs()
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

void on_segment(const std::string &segment)
{
    suggest_feed(segment);
}

void toggle_listening()
{
    soniox_set_listening(!soniox_is_listening());
}

void start_display()
{
    if (!display_start()) {
        return;
    }
    if (display_input() && bsp_display_lock(0)) {
        touch_cal_install(display_input());
        bsp_display_unlock();
    }

    // Recalibrate when nothing is stored, or when a finger is on the screen
    // at boot (give LVGL a few read cycles to see it).
    const bool have_cal = touch_cal_load();
    vTaskDelay(pdMS_TO_TICKS(300));
    const bool held = touch_cal_touch_down();
    if (held) {
        ESP_LOGI(TAG, "touch held at boot: recalibrating");
    }

    if (bsp_display_lock(0)) {
        if (!have_cal || held) {
            touch_cal_start(ui_live_build);
        } else {
            ui_live_build();
        }
        bsp_display_unlock();
    }
}

}  // namespace

extern "C" void app_main(void)
{
    ESP_LOGI(TAG, "KJV Cues starting");
    init_nvs();
    live_init();
    board_log_system_info();
    board_init();
    start_display();

    if (const kjv::BibleData *bible = bible_open()) {
        suggest_start(*bible);
    } else {
        live_set_stt(SttState::Error, "Bible data missing: idf.py bible-flash");
    }

    audio_start(soniox_send_pcm);
    button_start(toggle_listening);  // side BOOT button = Listen/Stop

    const Settings settings = settings_load();
    if (settings.wifi_ssid.empty()) {
        live_set_net(NetState::Off, "No Wi-Fi settings (secrets.h)");
        return;
    }
    wifi_start(settings);

    if (settings.soniox_key.empty()) {
        live_set_stt(SttState::Off, "No Soniox key (secrets.h)");
        return;
    }
    while (!wifi_wait_connected(30000)) {
        ESP_LOGW(TAG, "still waiting for Wi-Fi");
    }
    soniox_start(settings.soniox_key, on_segment);

    ESP_LOGI(TAG, "free internal: %u KB, free psram: %u KB",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}
