#include "ui_live.h"

#include "bsp/esp-bsp.h"
#include "live.h"
#include "lvgl.h"

namespace {

// The outer ~3px aren't visible and the corners are rounded, so keep content
// inside a safe inset.
constexpr int kSide = 20;
constexpr int kTop = 18;
constexpr int kBottom = 26;

lv_obj_t *g_status;
lv_obj_t *g_meter;
lv_obj_t *g_spans;
lv_span_t *g_final_span;
lv_span_t *g_interim_span;
uint32_t g_text_version = UINT32_MAX;

const char *net_icon(NetState s)
{
    return s == NetState::Connected ? LV_SYMBOL_WIFI : LV_SYMBOL_CLOSE;
}

uint32_t stt_color(SttState s)
{
    switch (s) {
    case SttState::Listening: return 0x60D060;
    case SttState::Error: return 0xFF6050;
    case SttState::Off: return 0x707070;
    default: return 0xFFC040;
    }
}

void refresh(lv_timer_t *)
{
    const LiveSnapshot s = live_get();

    lv_label_set_text_fmt(g_status, "%s  %s", net_icon(s.net), s.detail.c_str());
    lv_obj_set_style_text_color(g_status, lv_color_hex(stt_color(s.stt)), 0);

    // Map -60..-10 dBFS onto the meter.
    const int v = (int)LV_CLAMP(0.0f, (s.level_db + 60.0f) * 2.0f, 100.0f);
    lv_bar_set_value(g_meter, v, LV_ANIM_OFF);

    if (s.text_version != g_text_version) {
        g_text_version = s.text_version;
        // Strip the leading space Soniox puts on tokens.
        const size_t start = s.final_text.find_first_not_of(' ');
        const char *final_text = start == std::string::npos ? "" : s.final_text.c_str() + start;
        lv_spangroup_set_span_text(g_spans, g_final_span, final_text);
        std::string interim = s.interim_text;
        if (!interim.empty() && *final_text) interim.insert(0, " ");
        lv_spangroup_set_span_text(g_spans, g_interim_span, interim.c_str());
        lv_spangroup_refresh(g_spans);
        // Keep the newest words in view: pin the text block's bottom edge.
        lv_obj_align(g_spans, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    }
}

}  // namespace

void ui_live_build()
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_clean(scr);
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_scrollable(scr, false);

    g_status = lv_label_create(scr);
    lv_obj_set_width(g_status, BSP_LCD_H_RES - 2 * kSide - 40);
    lv_label_set_long_mode(g_status, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_align(g_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_status, &lv_font_montserrat_14, 0);
    lv_obj_align(g_status, LV_ALIGN_TOP_MID, 0, kTop + 4);

    g_meter = lv_bar_create(scr);
    lv_obj_set_size(g_meter, 180, 6);
    lv_bar_set_range(g_meter, 0, 100);
    lv_obj_set_style_bg_color(g_meter, lv_color_hex(0x202020), LV_PART_MAIN);
    lv_obj_set_style_bg_color(g_meter, lv_color_hex(0x40A0FF), LV_PART_INDICATOR);
    lv_obj_align(g_meter, LV_ALIGN_TOP_MID, 0, kTop + 28);

    // Transcript area: clips older lines off the top.
    lv_obj_t *area = lv_obj_create(scr);
    lv_obj_remove_style_all(area);
    const int top = kTop + 46;
    lv_obj_set_pos(area, kSide, top);
    lv_obj_set_size(area, BSP_LCD_H_RES - 2 * kSide, BSP_LCD_V_RES - top - kBottom);
    lv_obj_set_scrollable(area, false);

    g_spans = lv_spangroup_create(area);
    lv_obj_set_width(g_spans, BSP_LCD_H_RES - 2 * kSide);
    lv_obj_set_height(g_spans, LV_SIZE_CONTENT);
    lv_obj_set_style_text_font(g_spans, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_line_space(g_spans, 4, 0);

    g_final_span = lv_spangroup_add_span(g_spans);
    lv_style_set_text_color(lv_span_get_style(g_final_span), lv_color_white());
    g_interim_span = lv_spangroup_add_span(g_spans);
    lv_style_set_text_color(lv_span_get_style(g_interim_span), lv_color_hex(0x8C8C8C));
    lv_obj_align(g_spans, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    refresh(nullptr);
    lv_timer_create(refresh, 100, nullptr);
}
