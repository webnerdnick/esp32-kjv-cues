#include "ui_watch.h"

#include <ctime>

#include "battery.h"
#include "bsp/esp-bsp.h"
#include "clock.h"
#include "soniox.h"
#include "suggest.h"
#include "ui_scale.h"

LV_FONT_DECLARE(font_clock_112);

namespace {

using ui::px;

constexpr uint32_t kGold = 0xF0C860;
constexpr uint32_t kDim = 0x9A9A9A;
constexpr uint32_t kGreen = 0x60D060;

lv_obj_t *g_face;
lv_obj_t *g_listen_hit;  // tap area around the dot
lv_obj_t *g_listen_dot;
lv_obj_t *g_battery;
lv_obj_t *g_time;
lv_obj_t *g_ampm;
lv_obj_t *g_date;
lv_obj_t *g_verse;
lv_timer_t *g_timer;

lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, "");
    return l;
}

void show_listening()
{
    const bool on = soniox_is_listening();
    // Listening: a solid green dot. Stopped: a faint ring.
    lv_obj_set_style_bg_opa(g_listen_dot, on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(g_listen_dot, lv_color_hex(on ? kGreen : 0x505050), 0);
}

void show_battery()
{
    const BatteryState b = battery_get();
    lv_obj_set_hidden(g_battery, !b.present);
    if (!b.present) return;
    const int p = b.percent;
    const char *icon = b.charging ? LV_SYMBOL_CHARGE
                       : p < 0 || p >= 88 ? LV_SYMBOL_BATTERY_FULL
                       : p >= 63          ? LV_SYMBOL_BATTERY_3
                       : p >= 38          ? LV_SYMBOL_BATTERY_2
                       : p >= 13          ? LV_SYMBOL_BATTERY_1
                                          : LV_SYMBOL_BATTERY_EMPTY;
    if (p >= 0) {
        lv_label_set_text_fmt(g_battery, "%s  %d%%", icon, p);
    } else {
        lv_label_set_text(g_battery, icon);
    }
    const uint32_t color = b.charging || b.full ? kGreen : (p >= 0 && p <= 15) ? 0xFF6050 : 0xB0B0B0;
    lv_obj_set_style_text_color(g_battery, lv_color_hex(color), 0);
}

void show_time()
{
    if (!clock_valid()) {
        lv_label_set_text(g_time, "--:--");
        lv_label_set_text(g_ampm, "");
        lv_label_set_text(g_date, "Waiting for the time");
        return;
    }
    const time_t now = time(nullptr);
    tm t;
    localtime_r(&now, &t);
    const int hour12 = t.tm_hour % 12 == 0 ? 12 : t.tm_hour % 12;
    lv_label_set_text_fmt(g_time, "%d:%02d", hour12, t.tm_min);
    lv_label_set_text(g_ampm, t.tm_hour < 12 ? "AM" : "PM");
    char date[48];
    strftime(date, sizeof(date), "%A, %B %e", &t);
    // "%e" pads single-digit days with a space: "December  5".
    std::string d(date);
    const size_t dbl = d.find("  ");
    if (dbl != std::string::npos) d.erase(dbl, 1);
    lv_label_set_text(g_date, d.c_str());
}

void show_verse()
{
    const SuggestSnapshot s = suggest_get();
    if (s.items.empty()) {
        lv_obj_set_hidden(g_verse, true);
        return;
    }
    lv_obj_set_hidden(g_verse, false);
    lv_label_set_text(g_verse, s.items.front().label.c_str());
}

void refresh(lv_timer_t *)
{
    if (!ui_watch_shown()) return;
    show_listening();
    show_battery();
    show_time();
    show_verse();
}

void on_listen_tap(lv_event_t *)
{
    soniox_set_listening(!soniox_is_listening());
    show_listening();
}

}  // namespace

void ui_watch_build(lv_obj_t *screen)
{
    // The main screen may be rebuilt: drop the old face's timer.
    if (g_timer) lv_timer_delete(g_timer);
    g_face = lv_obj_create(screen);
    lv_obj_remove_style_all(g_face);
    lv_obj_set_size(g_face, BSP_LCD_H_RES, BSP_LCD_V_RES);
    lv_obj_set_style_bg_color(g_face, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(g_face, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(g_face, false);
    // Clickable so touches stop here (not on the verse card underneath);
    // gestures still bubble to the screen.
    lv_obj_set_clickable(g_face, true);

    // Top row: listening dot, battery.
    lv_obj_t *top = lv_obj_create(g_face);
    lv_obj_remove_style_all(top);
    lv_obj_set_size(top, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(top, px(18), 0);
    lv_obj_set_scrollable(top, false);
    lv_obj_set_gesture_bubble(top, true);
    lv_obj_align(top, LV_ALIGN_TOP_MID, 0, px(40));

    g_listen_hit = lv_obj_create(top);
    lv_obj_remove_style_all(g_listen_hit);
    lv_obj_set_size(g_listen_hit, px(40), px(40));
    lv_obj_set_ext_click_area(g_listen_hit, px(12));
    lv_obj_set_clickable(g_listen_hit, true);
    lv_obj_set_gesture_bubble(g_listen_hit, true);
    lv_obj_add_event_cb(g_listen_hit, on_listen_tap, LV_EVENT_CLICKED, nullptr);
    g_listen_dot = lv_obj_create(g_listen_hit);
    lv_obj_remove_style_all(g_listen_dot);
    lv_obj_set_size(g_listen_dot, px(16), px(16));
    lv_obj_set_style_radius(g_listen_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(g_listen_dot, lv_color_hex(kGreen), 0);
    lv_obj_set_style_border_width(g_listen_dot, 2, 0);
    lv_obj_set_clickable(g_listen_dot, false);
    lv_obj_center(g_listen_dot);

    g_battery = label(top, ui::font(24), 0xB0B0B0);

    // Time, with AM/PM sitting on its baseline.
    lv_obj_t *clock = lv_obj_create(g_face);
    lv_obj_remove_style_all(clock);
    lv_obj_set_size(clock, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(clock, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(clock, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(clock, px(8), 0);
    lv_obj_set_scrollable(clock, false);
    lv_obj_set_gesture_bubble(clock, true);
    lv_obj_align(clock, LV_ALIGN_CENTER, 0, -px(40));
    g_time = label(clock, &font_clock_112, 0xFFFFFF);
    g_ampm = label(clock, ui::font(24), kDim);
    lv_obj_set_style_pad_bottom(g_ampm, px(16), 0);

    g_date = label(g_face, ui::font(24), kDim);
    lv_obj_align(g_date, LV_ALIGN_CENTER, 0, px(56));

    g_verse = label(g_face, ui::font(24), kGold);
    lv_obj_set_width(g_verse, BSP_LCD_H_RES - px(60));
    lv_label_set_long_mode(g_verse, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(g_verse, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(g_verse, LV_ALIGN_BOTTOM_MID, 0, -px(56));

    lv_obj_set_hidden(g_face, true);
    g_timer = lv_timer_create(refresh, 500, nullptr);
}

void ui_watch_show(bool on)
{
    if (!g_face) return;
    lv_obj_set_hidden(g_face, !on);
    if (on) {
        lv_obj_move_foreground(g_face);
        refresh(nullptr);
    }
}

bool ui_watch_shown()
{
    return g_face && !lv_obj_is_hidden(g_face);
}
