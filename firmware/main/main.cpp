// KJV Cues firmware: microphone -> Soniox -> suggestion engine -> verse on screen.
//
// Boot: reset/scan the board, start the display, load (or run) touch
// calibration, then show the live screen. Audio runs immediately so the
// level meter works offline; Soniox starts once Wi-Fi is up.
//
// With no Wi-Fi saved (or after "Set up from phone"), it boots into setup
// instead: its own Wi-Fi network and a setup page for a phone (portal.cpp).

#include "audio.h"
#include "battery.h"
#include "bible.h"
#include "board.h"
#include "button.h"
#include "display.h"
#include "display_link.h"
#include "bsp/esp-bsp.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "live.h"
#include "lvgl.h"
#include "nvs_flash.h"
#include "portal.h"
#include "screen_sleep.h"
#include "transcript.h"
#include "clock.h"
#include "ota.h"
#include "settings.h"
#include "soniox.h"
#include "suggest.h"
#include "touch_cal.h"
#include "ui_live.h"
#include "ui_scale.h"
#include "ui_settings.h"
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
    transcript_text(segment);
    suggest_feed(segment);
    display_link_segment(segment);
}

// BOOT tap: wakes the screen if it's off, otherwise Listen/Stop.
void toggle_listening()
{
    bool woke = false;
    if (bsp_display_lock(0)) {
        woke = screen_wake();
        bsp_display_unlock();
    }
    if (!woke) soniox_set_listening(!soniox_is_listening());
}

void open_settings()
{
    if (bsp_display_lock(0)) {
        screen_wake();
        ui_settings_open();
        bsp_display_unlock();
    }
}

constexpr int kSplashMs = 1800;  // minimum time the title is up
constexpr int kFadeMs = 300;
int64_t g_splash_at;
lv_obj_t *g_splash;

// Screen on, title fading in. The rest of boot carries on meanwhile.
void start_display()
{
    if (!display_start()) {
        return;
    }
    if (bsp_display_lock(0)) {
        if (display_input()) touch_cal_install(display_input());
        lv_obj_t *scr = lv_screen_active();
        lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
        // Title with the version underneath, fading in and out together.
        g_splash = lv_obj_create(scr);
        lv_obj_remove_style_all(g_splash);
        lv_obj_set_size(g_splash, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(g_splash, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(g_splash, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_row(g_splash, ui::px(10), 0);
        lv_obj_t *title = lv_label_create(g_splash);
        lv_label_set_text(title, "KJV Cues");
        lv_obj_set_style_text_font(title, ui::font(40), 0);
        lv_obj_set_style_text_color(title, lv_color_hex(0xF0C860), 0);
        lv_obj_t *version = lv_label_create(g_splash);
        lv_label_set_text(version, ota_running_version());
        lv_obj_set_style_text_font(version, ui::font(32), 0);
        // Development builds have long names ("v0.1.2-3-gabc1234-dirty").
        lv_obj_set_width(version, BSP_LCD_H_RES - 40);
        lv_label_set_long_mode(version, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_align(version, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(version, lv_color_hex(0x9A9A9A), 0);
        lv_obj_center(g_splash);
        lv_obj_fade_in(g_splash, 600, 0);
        bsp_display_unlock();
    }
    g_splash_at = esp_timer_get_time();
}

// After the splash has had its time: touch calibration if needed, then the
// first real screen.
void finish_display(void (*build)())
{
    // Recalibrate when nothing is stored, or when a finger is on the screen
    // at boot (give LVGL a few read cycles to see it).
    const bool have_cal = touch_cal_load();
    vTaskDelay(pdMS_TO_TICKS(300));
    const bool held = touch_cal_touch_down();
    if (held) {
        ESP_LOGI(TAG, "touch held at boot: recalibrating");
    }

    const int shown_ms = (int)((esp_timer_get_time() - g_splash_at) / 1000);
    if (shown_ms < kSplashMs - kFadeMs) vTaskDelay(pdMS_TO_TICKS(kSplashMs - kFadeMs - shown_ms));
    if (g_splash && bsp_display_lock(0)) {
        lv_obj_fade_out(g_splash, kFadeMs, 0);
        bsp_display_unlock();
        vTaskDelay(pdMS_TO_TICKS(kFadeMs));
    }

    if (bsp_display_lock(0)) {
        g_splash = nullptr;
        if (!have_cal || held) {
            touch_cal_start(build);
        } else {
            build();
        }
        screen_sleep_start();
        bsp_display_unlock();
    }
}

}  // namespace

// Why the chip last restarted: a crash shows up as "crash" or "watchdog".
static const char *reset_reason_text()
{
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_SW: return "restart";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_BROWNOUT: return "low power (brownout)";
    case ESP_RST_USB: return "USB";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_EXT: return "reset pin";
    default: return "other";
    }
}

extern "C" void app_main(void)
{
    ESP_LOGI(TAG, "KJV Cues %s starting", ota_running_version());
    init_nvs();
    live_init();
    board_log_system_info();
    board_init();
    battery_start();

    const Settings settings = settings_load();
    if (settings.wifi_ssid.empty() || settings_take_setup_request()) {
        ESP_LOGI(TAG, "starting setup");
        start_display();
        finish_display(ui_setup_build);
        portal_start_setup(settings);
        ota_mark_good();  // screen and setup page are up
        return;
    }
    start_display();

    // Load the Bible while the title is showing.
    if (const kjv::BibleData *bible = bible_open()) {
        suggest_start(*bible, settings.anthropic_key);
    } else {
        live_set_stt(SttState::Error, "Bible data missing: idf.py bible-flash");
    }
    finish_display(ui_live_build);
    transcript_start();
    // After transcript_start, so it lands in the diagnostics file too.
    ESP_LOGI(TAG, "%s started; last reset: %s", ota_running_version(), reset_reason_text());

    audio_start(soniox_send_pcm);
    // Side BOOT button: tap = Listen/Stop, hold 3 s = settings.
    button_start(toggle_listening, open_settings);

    // No saved network for a minute: restart into setup, which keeps
    // looking for the saved ones and comes back when one works.
    wifi_start(60 * 1000, [] {
        settings_request_setup();
        esp_restart();
    });
    // ESP-NOW to a 7" display, if switched on in Settings.
    display_link_start();

    if (settings.soniox_key.empty()) {
        live_set_stt(SttState::Off, "No Soniox key: hold BOOT for settings");
        ota_mark_good();  // the screen works; keys come from the phone page
        return;
    }
    while (!wifi_wait_connected(30000)) {
        ESP_LOGW(TAG, "still waiting for Wi-Fi");
    }
    ota_mark_good();  // screen up and Wi-Fi joined: this version works
    clock_start();
    soniox_set_silence_pause(settings_silence_pause());
    soniox_start(settings.soniox_key, on_segment);

    ESP_LOGI(TAG, "free internal: %u KB, free psram: %u KB",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}
