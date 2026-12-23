#include "touch_cal.h"
#include "ui_scale.h"

#include "screen_sleep.h"

#include <cmath>

#include "bsp/esp-bsp.h"
#include "esp_log.h"
#include "nvs.h"

static const char *TAG = "touch_cal";

namespace {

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
volatile bool g_touch_down = false;

// Persisted in NVS (namespace "touch", key "cal").
struct StoredCal {
    uint32_t version;
    float x_scale, x_offset, y_scale, y_offset;
};
constexpr uint32_t kCalVersion = 1;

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
        ESP_LOGI(TAG, "saved");
    } else {
        ESP_LOGE(TAG, "save failed: %s", esp_err_to_name(err));
    }
}

bool g_swallow;  // the touch that woke the screen: hidden from LVGL until lifted

void calibrated_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    g_raw_read_cb(indev, data);
    g_touch_down = data->state == LV_INDEV_STATE_PRESSED;
    if (g_touch_down && screen_asleep()) {
        screen_wake();
        g_swallow = true;
    }
    if (g_swallow) {
        if (!g_touch_down) g_swallow = false;
        data->state = LV_INDEV_STATE_RELEASED;
    }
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
    void (*on_done)();
};

CalState g_cs;

void target_pos(int i, int *x, int *y)
{
    const int xs[3] = {kCalMargin, BSP_LCD_H_RES / 2, BSP_LCD_H_RES - 1 - kCalMargin};
    const int ys[3] = {kCalMargin, BSP_LCD_V_RES / 2, BSP_LCD_V_RES - 1 - kCalMargin};
    *x = xs[i % 3];
    *y = ys[i / 3];
}

void show_target()
{
    int x, y;
    target_pos(g_cs.idx, &x, &y);
    lv_obj_set_pos(g_cs.target, x - 20, y - 20);
    lv_label_set_text_fmt(g_cs.prompt, "Tap the centre of the +\n%d / %d", g_cs.idx + 1, kCalPoints);
    // Keep the prompt away from the current target.
    lv_obj_align(g_cs.prompt, y < BSP_LCD_V_RES / 2 ? LV_ALIGN_BOTTOM_MID : LV_ALIGN_TOP_MID, 0,
                 y < BSP_LCD_V_RES / 2 ? -110 : 110);
}

void finish()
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
    ESP_LOGI(TAG, "fit x: scale=%.4f offset=%.1f  y: scale=%.4f offset=%.1f", g_cal.x.scale,
             g_cal.x.offset, g_cal.y.scale, g_cal.y.offset);
    ESP_LOGI(TAG, "residual: mean=%.1fpx max=%.1fpx", err_sum / kCalPoints, err_max);
    save_cal();
    ESP_LOGI(TAG, "cal done");

    lv_obj_delete_async(g_cs.overlay);
    if (g_cs.on_done) {
        g_cs.on_done();
    }
}

void on_event(lv_event_t *e)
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
    target_pos(g_cs.idx, &tx, &ty);
    const int i = g_cs.idx;
    g_cs.raw_x[i] = g_cs.sum_x / g_cs.samples;
    g_cs.raw_y[i] = g_cs.sum_y / g_cs.samples;
    g_cs.tgt_x[i] = tx;
    g_cs.tgt_y[i] = ty;
    ESP_LOGI(TAG, "point %d target=(%d,%d) raw=(%.1f,%.1f) samples=%d", i + 1, tx, ty,
             g_cs.raw_x[i], g_cs.raw_y[i], g_cs.samples);
    if (++g_cs.idx == kCalPoints) {
        finish();
    } else {
        show_target();
    }
}

}  // namespace

void touch_cal_install(lv_indev_t *indev)
{
    g_raw_read_cb = lv_indev_get_read_cb(indev);
    lv_indev_set_read_cb(indev, calibrated_read);
}

bool touch_cal_load()
{
    nvs_handle_t h;
    if (nvs_open("touch", NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    StoredCal s{};
    size_t len = sizeof(s);
    const esp_err_t err = nvs_get_blob(h, "cal", &s, &len);
    nvs_close(h);
    if (err != ESP_OK || len != sizeof(s) || s.version != kCalVersion || s.x_scale < 0.5f ||
        s.x_scale > 1.5f || s.y_scale < 0.5f || s.y_scale > 1.5f) {
        return false;
    }
    g_cal.x = {s.x_scale, s.x_offset};
    g_cal.y = {s.y_scale, s.y_offset};
    g_cal.active = true;
    ESP_LOGI(TAG, "loaded: x %.4f%+.1f  y %.4f%+.1f", s.x_scale, s.x_offset, s.y_scale,
             s.y_offset);
    return true;
}

bool touch_cal_touch_down()
{
    return g_touch_down;
}

void touch_cal_start(void (*on_done)())
{
    g_cal.active = false;  // collect raw points

    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_scrollable(scr, false);

    g_cs = CalState{};
    g_cs.on_done = on_done;
    g_cs.overlay = lv_obj_create(scr);
    lv_obj_remove_style_all(g_cs.overlay);
    lv_obj_set_size(g_cs.overlay, BSP_LCD_H_RES, BSP_LCD_V_RES);
    lv_obj_set_clickable(g_cs.overlay, true);
    lv_obj_add_event_cb(g_cs.overlay, on_event, LV_EVENT_ALL, nullptr);

    // Crosshair: two 1px lines and a ring, 41x41, centred on the target.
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
    lv_obj_set_style_text_font(g_cs.prompt, ui::font(24), 0);
    lv_obj_set_style_text_align(g_cs.prompt, LV_TEXT_ALIGN_CENTER, 0);

    show_target();
    ESP_LOGI(TAG, "cal start");
}
