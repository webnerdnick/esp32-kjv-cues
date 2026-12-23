#include "display.h"

#include "bsp/esp-bsp.h"
#include "bsp/touch.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"

static const char *TAG = "display";

namespace {

constexpr int kDrawLines = 40;  // 368 x 40 x 2 B = 29 KB (410 wide on the 2.06: 32 KB)

lv_indev_t *g_input;
esp_lcd_panel_handle_t g_panel;
constexpr int kBrightness = 60;

// The panel needs even-aligned areas.
void round_area(lv_area_t *a)
{
    a->x1 &= ~1;
    a->y1 &= ~1;
    a->x2 |= 1;
    a->y2 |= 1;
}

}  // namespace

lv_display_t *display_start()
{
    const lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    ESP_ERROR_CHECK(lvgl_port_init(&port_cfg));

    esp_lcd_panel_handle_t panel = nullptr;
    esp_lcd_panel_io_handle_t io = nullptr;
    bsp_display_config_t bsp_cfg = {};
#if CONFIG_KJV_BOARD_AMOLED_2_06
    bsp_cfg.max_transfer_sz = BSP_LCD_H_RES * kDrawLines * 2;  // one draw buffer of RGB565
#endif
    ESP_ERROR_CHECK(bsp_display_new(&bsp_cfg, &panel, &io));
    g_panel = panel;

    lvgl_port_display_cfg_t cfg = {};
    cfg.io_handle = io;
    cfg.panel_handle = panel;
    cfg.buffer_size = BSP_LCD_H_RES * kDrawLines;
    cfg.double_buffer = false;
    cfg.hres = BSP_LCD_H_RES;
    cfg.vres = BSP_LCD_V_RES;
    cfg.rounder_cb = round_area;
    cfg.color_format = LV_COLOR_FORMAT_RGB565;
    cfg.flags.buff_dma = 1;
    cfg.flags.buff_spiram = 0;
    cfg.flags.swap_bytes = 1;
    lv_display_t *disp = lvgl_port_add_disp(&cfg);
    if (!disp) {
        ESP_LOGE(TAG, "lvgl_port_add_disp failed");
        return nullptr;
    }

    // Touch: the BSP probes CST816 vs FT3168 and sets the panel's x gap.
    esp_lcd_touch_handle_t tp = nullptr;
    ESP_ERROR_CHECK(bsp_touch_new(nullptr, &tp));
    lvgl_port_touch_cfg_t touch_cfg = {};
    touch_cfg.disp = disp;
    touch_cfg.handle = tp;
    g_input = lvgl_port_add_touch(&touch_cfg);
    if (!g_input) {
        ESP_LOGE(TAG, "lvgl_port_add_touch failed");
    }

    bsp_display_brightness_set(kBrightness);
    ESP_LOGI(TAG, "display started, %d-line draw buffer in internal DMA RAM", kDrawLines);
    return disp;
}

lv_indev_t *display_input()
{
    return g_input;
}

void display_set_on(bool on)
{
    if (!g_panel) return;
    if (on) {
        esp_lcd_panel_disp_on_off(g_panel, true);
        bsp_display_brightness_set(kBrightness);
    } else {
        bsp_display_brightness_set(0);
        esp_lcd_panel_disp_on_off(g_panel, false);
    }
}
