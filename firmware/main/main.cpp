// Phase 1 bring-up: confirm the board's chips, the display and touch.
//
// Serial log: chip/memory/partition info and an I2C scan.
// Screen: colour bars (colour order), nested edge frames (column offset and
// how many edge pixels are visible), and a dot that follows your finger with
// live coordinates (touch orientation).

#include <cinttypes>
#include <cmath>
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
#include "nvs.h"
#include "nvs_flash.h"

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

// TCA9554 outputs (from Waveshare's board_variant example).
constexpr uint32_t kExpLcdReset = IO_EXPANDER_PIN_NUM_0;
constexpr uint32_t kExpPanelPower = IO_EXPANDER_PIN_NUM_1;
constexpr uint32_t kExpTouchReset = IO_EXPANDER_PIN_NUM_2;
constexpr uint32_t kExpSdCs = IO_EXPANDER_PIN_NUM_7;

// Power-cycle and reset the panel and touch controller. The BSP doesn't do
// this, so after a software reset (e.g. right after flashing) the panel can
// be left in a state where it ignores the init sequence until it's replugged.
void reset_panel_and_touch()
{
    esp_io_expander_handle_t exp = bsp_io_expander_init();
    if (!exp) {
        ESP_LOGW(TAG, "TCA9554 not available; skipping panel reset");
        return;
    }
    const uint32_t outputs = kExpLcdReset | kExpPanelPower | kExpTouchReset | kExpSdCs;
    ESP_ERROR_CHECK(esp_io_expander_set_dir(exp, outputs, IO_EXPANDER_OUTPUT));
    ESP_ERROR_CHECK(esp_io_expander_set_level(exp, kExpLcdReset | kExpPanelPower | kExpTouchReset, 0));
    ESP_ERROR_CHECK(esp_io_expander_set_level(exp, kExpSdCs, 1));
    vTaskDelay(pdMS_TO_TICKS(20));
    ESP_ERROR_CHECK(esp_io_expander_set_level(exp, outputs, 1));
    vTaskDelay(pdMS_TO_TICKS(150));
    ESP_LOGI(TAG, "panel and touch reset via TCA9554");
}

// Returns a short description of the detected board revision.
const char *scan_i2c()
{
    ESP_ERROR_CHECK(bsp_i2c_init());
    reset_panel_and_touch();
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

// ---- Touch calibration ------------------------------------------------------
// Nine crosshair targets; for each tap we average the raw points reported
// while the finger is down. A least-squares fit per axis gives
// display = scale * raw + offset, which is then applied to every touch by
// wrapping the LVGL input device's read callback.

struct AxisFit {
    float scale = 1.0f;
    float offset = 0.0f;
};

struct TouchCal {
    AxisFit x, y;
    bool active = false;
};

TouchCal g_cal;
lv_indev_read_cb_t g_raw_read_cb;
const char *g_revision = "";
volatile bool g_touch_down = false;

// Persisted in NVS (namespace "touch", key "cal").
struct StoredCal {
    uint32_t version;
    float x_scale, x_offset, y_scale, y_offset;
};
constexpr uint32_t kCalVersion = 1;

bool load_cal()
{
    nvs_handle_t h;
    if (nvs_open("touch", NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    StoredCal s{};
    size_t len = sizeof(s);
    const esp_err_t err = nvs_get_blob(h, "cal", &s, &len);
    nvs_close(h);
    if (err != ESP_OK || len != sizeof(s) || s.version != kCalVersion ||
        s.x_scale < 0.5f || s.x_scale > 1.5f || s.y_scale < 0.5f || s.y_scale > 1.5f) {
        return false;
    }
    g_cal.x = {s.x_scale, s.x_offset};
    g_cal.y = {s.y_scale, s.y_offset};
    g_cal.active = true;
    ESP_LOGI(TAG, "touch cal loaded: x %.4f%+.1f  y %.4f%+.1f", s.x_scale, s.x_offset,
             s.y_scale, s.y_offset);
    return true;
}

void save_cal()
{
    const StoredCal s{kCalVersion, g_cal.x.scale, g_cal.x.offset, g_cal.y.scale, g_cal.y.offset};
    nvs_handle_t h;
    esp_err_t err = nvs_open("touch", NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_blob(h, "cal", &s, sizeof(s));
        if (err == ESP_OK) {
            err = nvs_commit(h);
        }
        nvs_close(h);
    }
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "touch cal saved");
    } else {
        ESP_LOGE(TAG, "touch cal save failed: %s", esp_err_to_name(err));
    }
}

void calibrated_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    g_raw_read_cb(indev, data);
    g_touch_down = data->state == LV_INDEV_STATE_PRESSED;
    if (!g_cal.active) {
        return;
    }
    const float x = g_cal.x.scale * data->point.x + g_cal.x.offset;
    const float y = g_cal.y.scale * data->point.y + g_cal.y.offset;
    data->point.x = (int32_t)LV_CLAMP(0.0f, x + 0.5f, (float)(BSP_LCD_H_RES - 1));
    data->point.y = (int32_t)LV_CLAMP(0.0f, y + 0.5f, (float)(BSP_LCD_V_RES - 1));
}

AxisFit fit_axis(const float *raw, const float *target, int n)
{
    float mr = 0, mt = 0;
    for (int i = 0; i < n; i++) {
        mr += raw[i];
        mt += target[i];
    }
    mr /= n;
    mt /= n;
    float cov = 0, var = 0;
    for (int i = 0; i < n; i++) {
        cov += (raw[i] - mr) * (target[i] - mt);
        var += (raw[i] - mr) * (raw[i] - mr);
    }
    AxisFit f;
    if (var > 1.0f) {
        f.scale = cov / var;
        f.offset = mt - f.scale * mr;
    }
    return f;
}

constexpr int kCalMargin = 40;
constexpr int kCalPoints = 9;

struct CalState {
    lv_obj_t *overlay;
    lv_obj_t *target;
    lv_obj_t *prompt;
    int idx;
    float sum_x, sum_y;
    int samples;
    float raw_x[kCalPoints], raw_y[kCalPoints];
    float tgt_x[kCalPoints], tgt_y[kCalPoints];
};

CalState g_cs;

void build_test_screen(const char *revision);

void cal_target_pos(int i, int *x, int *y)
{
    const int xs[3] = {kCalMargin, BSP_LCD_H_RES / 2, BSP_LCD_H_RES - 1 - kCalMargin};
    const int ys[3] = {kCalMargin, BSP_LCD_V_RES / 2, BSP_LCD_V_RES - 1 - kCalMargin};
    *x = xs[i % 3];
    *y = ys[i / 3];
}

void cal_show_target()
{
    int x, y;
    cal_target_pos(g_cs.idx, &x, &y);
    lv_obj_set_pos(g_cs.target, x - 20, y - 20);
    lv_label_set_text_fmt(g_cs.prompt, "Tap the centre of the +\n%d / %d", g_cs.idx + 1, kCalPoints);
    // Keep the prompt away from the current target.
    lv_obj_align(g_cs.prompt, y < BSP_LCD_V_RES / 2 ? LV_ALIGN_BOTTOM_MID : LV_ALIGN_TOP_MID, 0,
                 y < BSP_LCD_V_RES / 2 ? -110 : 110);
}

void cal_finish()
{
    g_cal.x = fit_axis(g_cs.raw_x, g_cs.tgt_x, kCalPoints);
    g_cal.y = fit_axis(g_cs.raw_y, g_cs.tgt_y, kCalPoints);
    g_cal.active = true;
    float err_sum = 0, err_max = 0;
    for (int i = 0; i < kCalPoints; i++) {
        const float dx = g_cal.x.scale * g_cs.raw_x[i] + g_cal.x.offset - g_cs.tgt_x[i];
        const float dy = g_cal.y.scale * g_cs.raw_y[i] + g_cal.y.offset - g_cs.tgt_y[i];
        const float e = sqrtf(dx * dx + dy * dy);
        err_sum += e;
        err_max = e > err_max ? e : err_max;
    }
    ESP_LOGI(TAG, "cal fit x: scale=%.4f offset=%.1f  y: scale=%.4f offset=%.1f",
             g_cal.x.scale, g_cal.x.offset, g_cal.y.scale, g_cal.y.offset);
    ESP_LOGI(TAG, "cal residual: mean=%.1fpx max=%.1fpx", err_sum / kCalPoints, err_max);
    save_cal();
    ESP_LOGI(TAG, "cal done");

    lv_obj_delete_async(g_cs.overlay);
    build_test_screen(g_revision);
}

void cal_event(lv_event_t *e)
{
    const lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_active();
    if (!indev) {
        return;
    }
    if (code == LV_EVENT_PRESSED) {
        g_cs.sum_x = g_cs.sum_y = 0;
        g_cs.samples = 0;
    }
    if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING) {
        lv_point_t p;
        lv_indev_get_point(indev, &p);
        g_cs.sum_x += p.x;
        g_cs.sum_y += p.y;
        g_cs.samples++;
        return;
    }
    if (code != LV_EVENT_RELEASED || g_cs.samples == 0) {
        return;
    }
    int tx, ty;
    cal_target_pos(g_cs.idx, &tx, &ty);
    const int i = g_cs.idx;
    g_cs.raw_x[i] = g_cs.sum_x / g_cs.samples;
    g_cs.raw_y[i] = g_cs.sum_y / g_cs.samples;
    g_cs.tgt_x[i] = tx;
    g_cs.tgt_y[i] = ty;
    ESP_LOGI(TAG, "cal %d target=(%d,%d) raw=(%.1f,%.1f) samples=%d", i + 1, tx, ty,
             g_cs.raw_x[i], g_cs.raw_y[i], g_cs.samples);
    if (++g_cs.idx == kCalPoints) {
        cal_finish();
    } else {
        cal_show_target();
    }
}

void install_touch_correction(lv_indev_t *indev)
{
    g_raw_read_cb = lv_indev_get_read_cb(indev);
    lv_indev_set_read_cb(indev, calibrated_read);
}

void start_calibration()
{
    g_cal.active = false;  // collect raw points

    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_scrollable(scr, false);

    g_cs = CalState{};
    g_cs.overlay = lv_obj_create(scr);
    lv_obj_remove_style_all(g_cs.overlay);
    lv_obj_set_size(g_cs.overlay, BSP_LCD_H_RES, BSP_LCD_V_RES);
    lv_obj_set_clickable(g_cs.overlay, true);
    lv_obj_add_event_cb(g_cs.overlay, cal_event, LV_EVENT_ALL, nullptr);

    // Crosshair: two 1px lines and a ring, 40x40, centred on the target.
    g_cs.target = lv_obj_create(g_cs.overlay);
    lv_obj_remove_style_all(g_cs.target);
    lv_obj_set_size(g_cs.target, 41, 41);
    lv_obj_set_clickable(g_cs.target, false);
    lv_obj_t *ring = lv_obj_create(g_cs.target);
    lv_obj_remove_style_all(ring);
    lv_obj_set_size(ring, 21, 21);
    lv_obj_center(ring);
    lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_color(ring, lv_color_hex(0xFFD060), 0);
    lv_obj_set_style_border_opa(ring, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ring, 2, 0);
    lv_obj_set_clickable(ring, false);
    for (int v = 0; v < 2; v++) {
        lv_obj_t *line = lv_obj_create(g_cs.target);
        lv_obj_remove_style_all(line);
        lv_obj_set_size(line, v ? 1 : 41, v ? 41 : 1);
        lv_obj_set_pos(line, v ? 20 : 0, v ? 0 : 20);
        lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(line, lv_color_white(), 0);
        lv_obj_set_clickable(line, false);
    }

    g_cs.prompt = lv_label_create(g_cs.overlay);
    lv_obj_set_style_text_color(g_cs.prompt, lv_color_white(), 0);
    lv_obj_set_style_text_font(g_cs.prompt, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_align(g_cs.prompt, LV_TEXT_ALIGN_CENTER, 0);

    cal_show_target();
    ESP_LOGI(TAG, "cal start");
}

// ---- Test screen ------------------------------------------------------------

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

    // Nested 1px frames, outermost first: red (pixel 0), green (1), blue (2),
    // white (3), then a 2px orange frame at 8px. Whichever colour is the
    // outermost visible one on each side says how many edge pixels are
    // hidden or shifted off the panel.
    static const uint32_t frame_colors[] = {0xFF0000, 0x00FF00, 0x0000FF, 0xFFFFFF};
    for (int i = 0; i < 5; i++) {
        const int inset = i < 4 ? i : 8;
        lv_obj_t *frame = lv_obj_create(scr);
        lv_obj_remove_style_all(frame);
        lv_obj_set_pos(frame, inset, inset);
        lv_obj_set_size(frame, BSP_LCD_H_RES - 2 * inset, BSP_LCD_V_RES - 2 * inset);
        lv_obj_set_style_border_color(frame, lv_color_hex(i < 4 ? frame_colors[i] : 0xFF8000), 0);
        lv_obj_set_style_border_opa(frame, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(frame, i < 4 ? 1 : 2, 0);
        lv_obj_set_clickable(frame, false);
    }

    lv_obj_t *title = lv_label_create(scr);
    lv_label_set_text(title, "KJV Cues bring-up");
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_24, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 90);

    lv_obj_t *rev = lv_label_create(scr);
    lv_label_set_text_fmt(rev, "%s\n%d x %d\n%s", revision, BSP_LCD_H_RES, BSP_LCD_V_RES,
                          g_cal.active ? "touch calibrated" : "touch uncalibrated");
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
    esp_err_t nvs_err = nvs_flash_init();
    if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES || nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs_err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs_err);
    log_system_info();
    const char *revision = scan_i2c();
    ESP_LOGI(TAG, "board revision: %s", revision);

    lv_display_t *disp = bsp_display_start();
    if (!disp) {
        ESP_LOGE(TAG, "display start failed");
        return;
    }
    bsp_display_brightness_set(60);

    g_revision = revision;
    if (bsp_display_lock(0)) {
        install_touch_correction(bsp_display_get_input_dev());
        bsp_display_unlock();
    }

    // Recalibrate when nothing is stored, or when a finger is on the screen
    // at boot (give LVGL a few read cycles to see it).
    const bool have_cal = load_cal();
    vTaskDelay(pdMS_TO_TICKS(300));
    const bool held = g_touch_down;
    if (held) {
        ESP_LOGI(TAG, "touch held at boot: recalibrating");
    }

    if (bsp_display_lock(0)) {
        if (!have_cal || held) {
            start_calibration();
        } else {
            build_test_screen(revision);
        }
        bsp_display_unlock();
    }

    ESP_LOGI(TAG, "free internal: %u KB, free psram: %u KB",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}
