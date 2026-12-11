// Phase 1 bring-up: confirm the board's chips, the display and touch.
//
// Serial log: chip/memory/partition info and an I2C scan.
// Screen: colour bars (colour order), a 1px frame on the outer pixels
// (column offset — all four edges should be visible), and a dot that follows
// your finger with live coordinates (touch orientation).

#include <cinttypes>
#include <cstdio>

#include "bsp/esp-bsp.h"
#include "driver/i2c_master.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_psram.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"

static const char *TAG = "kjv";

namespace {

struct KnownDevice {
    uint8_t addr;
    const char *name;
};

constexpr KnownDevice kKnown[] = {
    {0x15, "CST816/CST820 touch (newer revision)"},
    {0x18, "ES8311 audio codec"},
    {0x20, "TCA9554 IO expander"},
    {0x34, "AXP2101 power management"},
    {0x38, "FT3168 touch (original revision)"},
    {0x51, "PCF85063 RTC"},
    {0x6B, "QMI8658 IMU"},
};

const char *known_name(uint8_t addr)
{
    for (const auto &d : kKnown) {
        if (d.addr == addr) {
            return d.name;
        }
    }
    return "unknown";
}

void log_system_info()
{
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    ESP_LOGI(TAG, "chip: ESP32-S3 rev %d, %d cores", chip.revision, chip.cores);

    uint32_t flash_size = 0;
    esp_flash_get_size(nullptr, &flash_size);
    ESP_LOGI(TAG, "flash: %" PRIu32 " MB, psram: %u KB", flash_size / (1024 * 1024),
             (unsigned)(esp_psram_get_size() / 1024));

    esp_partition_iterator_t it =
        esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, nullptr);
    for (; it; it = esp_partition_next(it)) {
        const esp_partition_t *p = esp_partition_get(it);
        ESP_LOGI(TAG, "partition %-9s @0x%06" PRIx32 " %" PRIu32 " KB", p->label, p->address,
                 p->size / 1024);
    }
    esp_partition_iterator_release(it);
}

// Returns a short description of the detected board revision.
const char *scan_i2c()
{
    ESP_ERROR_CHECK(bsp_i2c_init());
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();

    bool has_ft3168 = false, has_cst = false;
    int found = 0;
    for (uint8_t addr = 0x08; addr < 0x78; addr++) {
        if (i2c_master_probe(bus, addr, 50) == ESP_OK) {
            ESP_LOGI(TAG, "i2c 0x%02X  %s", addr, known_name(addr));
            found++;
            has_ft3168 |= addr == 0x38;
            has_cst |= addr == 0x15;
        }
    }
    ESP_LOGI(TAG, "i2c scan: %d device(s)", found);

    if (has_ft3168) {
        return "SH8601 + FT3168 (original)";
    }
    if (has_cst) {
        return "CO5300 + CST816 (newer)";
    }
    return "touch not found";
}

lv_obj_t *g_dot;
lv_obj_t *g_coords;

void on_touch(lv_event_t *e)
{
    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return;
    }
    lv_point_t p;
    lv_indev_get_point(indev, &p);
    lv_obj_set_pos(g_dot, p.x - 12, p.y - 12);
    lv_obj_set_hidden(g_dot, false);
    lv_label_set_text_fmt(g_coords, "touch  x=%d  y=%d", (int)p.x, (int)p.y);
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
        ESP_LOGI(TAG, "touch x=%d y=%d", (int)p.x, (int)p.y);
    }
}

void build_test_screen(const char *revision)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_scrollable(scr, false);
    lv_obj_set_clickable(scr, true);

    // Colour bars: white, yellow, cyan, green, magenta, red, blue, grey.
    static const uint32_t colors[] = {0xFFFFFF, 0xFFFF00, 0x00FFFF, 0x00FF00,
                                      0xFF00FF, 0xFF0000, 0x0000FF, 0x808080};
    const int32_t w = BSP_LCD_H_RES, bar_w = w / 8;
    for (int i = 0; i < 8; i++) {
        lv_obj_t *bar = lv_obj_create(scr);
        lv_obj_remove_style_all(bar);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(bar, lv_color_hex(colors[i]), 0);
        lv_obj_set_size(bar, i == 7 ? w - bar_w * 7 : bar_w, 60);
        lv_obj_set_pos(bar, i * bar_w, 0);
        lv_obj_set_clickable(bar, false);
    }

    // 1px frame on the outermost pixels. If the column offset is wrong,
    // the left or right edge will be missing.
    lv_obj_t *frame = lv_obj_create(scr);
    lv_obj_remove_style_all(frame);
    lv_obj_set_size(frame, BSP_LCD_H_RES, BSP_LCD_V_RES);
    lv_obj_set_style_border_color(frame, lv_color_hex(0xFF3030), 0);
    lv_obj_set_style_border_width(frame, 1, 0);
    lv_obj_set_clickable(frame, false);

    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "KJV Cues bring-up");
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_24, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 90);

    lv_obj_t *rev = lv_label_create(scr);
    lv_label_set_text_fmt(rev, "%s\n%d x %d", revision, BSP_LCD_H_RES, BSP_LCD_V_RES);
    lv_obj_set_style_text_align(rev, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(rev, lv_color_hex(0xB0B0B0), 0);
    lv_obj_align(rev, LV_ALIGN_TOP_MID, 0, 130);

    g_coords = lv_label_create(scr);
    lv_label_set_text(g_coords, "touch the screen");
    lv_obj_set_style_text_color(g_coords, lv_color_hex(0xFFD060), 0);
    lv_obj_set_style_text_font(g_coords, &lv_font_montserrat_24, 0);
    lv_obj_align(g_coords, LV_ALIGN_BOTTOM_MID, 0, -40);

    g_dot = lv_obj_create(scr);
    lv_obj_remove_style_all(g_dot);
    lv_obj_set_size(g_dot, 24, 24);
    lv_obj_set_style_radius(g_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(g_dot, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(g_dot, lv_color_hex(0xFFD060), 0);
    lv_obj_set_hidden(g_dot, true);
    lv_obj_set_clickable(g_dot, false);

    lv_obj_add_event_cb(scr, on_touch, LV_EVENT_PRESSED, nullptr);
    lv_obj_add_event_cb(scr, on_touch, LV_EVENT_PRESSING, nullptr);
}

}  // namespace

extern "C" void app_main(void)
{
    ESP_LOGI(TAG, "KJV Cues bring-up");
    log_system_info();
    const char *revision = scan_i2c();
    ESP_LOGI(TAG, "board revision: %s", revision);

    lv_display_t *disp = bsp_display_start();
    if (!disp) {
        ESP_LOGE(TAG, "display start failed");
        return;
    }
    bsp_display_brightness_set(60);

    if (bsp_display_lock(0)) {
        build_test_screen(revision);
        bsp_display_unlock();
    }

    ESP_LOGI(TAG, "free internal: %u KB, free psram: %u KB",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}
