#include "ui_live.h"

#include "bsp/esp-bsp.h"
#include "battery.h"
#include "display.h"
#include "live.h"
#include "soniox.h"
#include "suggest.h"
#include "ui_settings.h"
#include "lvgl.h"
#include "ui_scale.h"
#if CONFIG_KJV_BOARD_AMOLED_2_06
#include "ui_watch.h"
#endif

namespace {

// The outer ~3px aren't visible and the corners are rounded, so keep content
// inside a safe inset.
using ui::px;
constexpr int kSide = px(20);
constexpr int kTop = px(18);
constexpr int kBottom = px(26);
// 52 px tall, its bottom edge ui::kButtonBottom from the bottom.
constexpr int kButtonH = px(52);
constexpr int kButtonBottom = ui::kButtonBottom;

lv_obj_t *g_button;
lv_obj_t *g_button_label;
int g_button_state = -1;

lv_obj_t *g_topbar;   // battery + status, centred together
lv_obj_t *g_battery;  // hidden when there's no battery
lv_obj_t *g_status;
int g_topbar_w;
lv_obj_t *g_meter;
lv_obj_t *g_spans;
lv_span_t *g_final_span;
lv_span_t *g_interim_span;
uint32_t g_text_version = UINT32_MAX;

// Suggestion card.
lv_obj_t *g_card;
lv_obj_t *g_header;
lv_obj_t *g_ref;
lv_obj_t *g_reason;
lv_obj_t *g_position;
lv_obj_t *g_verse_box;
lv_obj_t *g_strip;       // transcript strip
lv_obj_t *g_strip_rule;  // line above it
int g_card_h;            // card height with the strip showing
int g_card_h_tall;       // card height reaching down over the strip
constexpr int kVerseTop = px(36);
lv_obj_t *g_verse;
lv_obj_t *g_empty;
SuggestSnapshot g_suggestions;
size_t g_index = 0;  // 0 = newest
size_t g_shown_index = SIZE_MAX;
int g_shown_id = -1;

uint32_t source_color(const std::string &source)
{
    if (source == "mentioned") return 0x60B0FF;
    if (source == "claude") return 0xB898FF;
    if (source == "topic") return 0xE0A040;
    return 0x80C080;  // search
}

// Pixel width of a single line of (ASCII) text.
int32_t text_width(const std::string &text, const lv_font_t *font)
{
    int32_t w = 0;
    for (size_t i = 0; i < text.size(); i++) {
        const uint32_t next = i + 1 < text.size() ? (uint8_t)text[i + 1] : 0;
        w += lv_font_get_glyph_width(font, (uint8_t)text[i], next);
    }
    return w;
}

void set_card_height(int h)
{
    lv_obj_set_height(g_card, h);
    lv_obj_set_height(g_verse_box, h - kVerseTop);
    lv_obj_update_layout(g_card);
}

// Largest font that shows the whole passage without scrolling, down to
// 20 px (smaller is hard to read at a glance). If 20 px doesn't fit, the
// card grows down over the transcript strip; anything still longer scrolls.
void fit_verse_font()
{
    set_card_height(g_card_h);
    lv_obj_set_hidden(g_strip, false);
    lv_obj_set_hidden(g_strip_rule, false);
    static const lv_font_t *const kFonts[] = {ui::font(24), ui::font(20)};
    for (const lv_font_t *font : kFonts) {
        lv_obj_set_style_text_font(g_verse, font, 0);
        lv_obj_update_layout(g_verse);
        if (lv_obj_get_height(g_verse) <= lv_obj_get_content_height(g_verse_box)) return;
    }
    lv_obj_set_hidden(g_strip, true);
    lv_obj_set_hidden(g_strip_rule, true);
    set_card_height(g_card_h_tall);
}

void show_suggestion()
{
    const auto &items = g_suggestions.items;
    lv_obj_set_hidden(g_empty, !items.empty());
    lv_obj_set_hidden(g_card, items.empty());
    if (items.empty()) return;
    if (g_index >= items.size()) g_index = items.size() - 1;
    const ShownSuggestion &s = items[g_index];
    if (s.id == g_shown_id && g_index == g_shown_index) return;
    g_shown_id = s.id;
    g_shown_index = g_index;

    lv_label_set_text_fmt(g_reason, LV_SYMBOL_BULLET " %s", s.reason.c_str());
    lv_obj_set_style_text_color(g_reason, lv_color_hex(source_color(s.source)), 0);
    if (items.size() > 1) {
        lv_label_set_text_fmt(g_position, "%u / %u", (unsigned)(g_index + 1), (unsigned)items.size());
    } else {
        lv_label_set_text(g_position, "");
    }
    // Reference, reason and position share one row. Long book names switch
    // to the abbreviated label so the reason keeps some room.
    // The reference gets its exact text width (never wraps); the reason
    // takes what's left and truncates.
    const lv_font_t *ref_font = ui::font(24);
    const int32_t max_ref = lv_obj_get_width(g_card) * 2 / 3;
    const std::string *ref = &s.label;
    if (text_width(*ref, ref_font) > max_ref) ref = &s.short_label;
    lv_label_set_text(g_ref, ref->c_str());
    lv_obj_set_width(g_ref, LV_MIN(text_width(*ref, ref_font) + 2, lv_obj_get_width(g_card) - px(60)));
    lv_label_set_text(g_verse, s.text.c_str());
    fit_verse_font();
    lv_obj_scroll_to_y(g_verse_box, 0, LV_ANIM_OFF);
}

// A swipe up that starts low on the screen (transcript strip / button)
// opens settings. Higher up, vertical drags belong to the verse text.
// Where the finger is when LVGL reports it: 70 px (1.8) above the
// transcript strip, as the gesture fires after some upward travel. Set in
// ui_live_build (230 on the 1.8).
int g_swipe_up_min_y;
int g_card_top;     // top of the verse card: above it is the status line
int g_press_y = -1;  // where the current touch started

void on_press(lv_event_t *)
{
    lv_point_t pt;
    lv_indev_get_point(display_input(), &pt);
    g_press_y = pt.y;
}
bool g_swiped;                     // this touch was a swipe, not a button tap

void on_gesture(lv_event_t *)
{
    lv_indev_t *indev = lv_indev_active();
    const lv_dir_t dir = lv_indev_get_gesture_dir(indev);
#if CONFIG_KJV_BOARD_AMOLED_2_06
    // Watch face: swipe down from the status line shows it; while it's up,
    // swipe up hides it and other swipes do nothing.
    if (ui_watch_shown()) {
        if (dir == LV_DIR_TOP) ui_watch_show(false);
        return;
    }
    if (dir == LV_DIR_BOTTOM && g_press_y >= 0 && g_press_y < g_card_top) {
        ui_watch_show(true);
        return;
    }
#endif
    if (dir == LV_DIR_TOP) {
        lv_point_t pt;
        lv_indev_get_point(indev, &pt);
        if (pt.y >= g_swipe_up_min_y) {
            g_swiped = true;
            ui_settings_open();
        }
        return;
    }
    const size_t n = g_suggestions.items.size();
    if (dir == LV_DIR_LEFT && g_index + 1 < n) {
        g_index++;  // older
    } else if (dir == LV_DIR_RIGHT && g_index > 0) {
        g_index--;  // newer
    } else {
        return;
    }
    show_suggestion();
}

// "<icon> 87%": the icon fills in steps, a bolt while charging.
void show_battery()
{
    const BatteryState b = battery_get();
    lv_obj_set_hidden(g_battery, !b.present);
    int battery_w = 0;
    if (b.present) {
        const int p = b.percent;
        const char *icon = b.charging ? LV_SYMBOL_CHARGE
                           : p < 0    ? LV_SYMBOL_BATTERY_FULL
                           : p >= 88  ? LV_SYMBOL_BATTERY_FULL
                           : p >= 63  ? LV_SYMBOL_BATTERY_3
                           : p >= 38  ? LV_SYMBOL_BATTERY_2
                           : p >= 13  ? LV_SYMBOL_BATTERY_1
                                      : LV_SYMBOL_BATTERY_EMPTY;
        if (p >= 0) {
            lv_label_set_text_fmt(g_battery, "%s %d%%", icon, p);
        } else {
            lv_label_set_text(g_battery, icon);
        }
        const uint32_t color = b.charging || b.full ? 0x60D060 : (p >= 0 && p <= 15) ? 0xFF6050 : 0xB0B0B0;
        lv_obj_set_style_text_color(g_battery, lv_color_hex(color), 0);
        lv_obj_update_layout(g_battery);
        battery_w = lv_obj_get_width(g_battery) + px(14);
    }
    // The status text gets what's left, and truncates first.
    lv_obj_set_style_max_width(g_status, g_topbar_w - battery_w, 0);
}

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

void on_button(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
        g_swiped = false;
        return;
    }
    if (g_swiped) return;  // swiping up from the button opens settings, not Stop
    soniox_set_listening(!soniox_is_listening());
}

void refresh(lv_timer_t *)
{
    const LiveSnapshot s = live_get();

    if ((int)s.listening != g_button_state) {
        g_button_state = s.listening;
        lv_label_set_text(g_button_label, s.listening ? LV_SYMBOL_STOP "  Stop" : LV_SYMBOL_PLAY "  Listen");
        lv_obj_set_style_bg_color(g_button, lv_color_hex(s.listening ? 0xB03030 : 0x2E7D32), 0);
    }

    show_battery();
    lv_label_set_text_fmt(g_status, "%s  %s", net_icon(s.net), s.detail.c_str());
    lv_obj_set_style_text_color(g_status, lv_color_hex(stt_color(s.stt)), 0);

    // The meter only means something while audio is going out.
    lv_obj_set_hidden(g_meter, !s.listening);
    // Map -60..-10 dBFS onto the meter.
    const int v = (int)LV_CLAMP(0.0f, (s.level_db + 60.0f) * 2.0f, 100.0f);
    lv_bar_set_value(g_meter, v, LV_ANIM_OFF);

    if (suggest_version() != g_suggestions.version) {
        g_suggestions = suggest_get();
        g_index = 0;  // jump to the newest
        g_shown_id = -1;
        show_suggestion();
    }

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

    // Top line: battery (when there is one), then the Wi-Fi/status text.
    g_topbar_w = BSP_LCD_H_RES - 2 * kSide - px(40);
    g_topbar = lv_obj_create(scr);
    lv_obj_remove_style_all(g_topbar);
    lv_obj_set_size(g_topbar, g_topbar_w, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(g_topbar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(g_topbar, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(g_topbar, px(14), 0);
    lv_obj_set_scrollable(g_topbar, false);
    lv_obj_align(g_topbar, LV_ALIGN_TOP_MID, 0, kTop + px(4));

    g_battery = lv_label_create(g_topbar);
    lv_obj_set_style_text_font(g_battery, ui::font(14), 0);
    lv_obj_set_hidden(g_battery, true);

    g_status = lv_label_create(g_topbar);
    lv_obj_set_width(g_status, LV_SIZE_CONTENT);
    lv_label_set_long_mode(g_status, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_max_width(g_status, g_topbar_w, 0);
    lv_obj_set_style_text_font(g_status, ui::font(14), 0);

    g_meter = lv_bar_create(scr);
    lv_obj_set_size(g_meter, px(180), px(6));
    lv_bar_set_range(g_meter, 0, 100);
    lv_obj_set_style_bg_color(g_meter, lv_color_hex(0x202020), LV_PART_MAIN);
    lv_obj_set_style_bg_color(g_meter, lv_color_hex(0x40A0FF), LV_PART_INDICATOR);
    lv_obj_align(g_meter, LV_ALIGN_TOP_MID, 0, kTop + px(28));

    // Suggestion card, between the meter and the transcript strip.
    const int card_top = kTop + px(44);
    const int strip_h = px(38);
    const int strip_top = BSP_LCD_V_RES - kButtonBottom - kButtonH - px(10) - strip_h;
    const int card_w = BSP_LCD_H_RES - 2 * kSide;
    const int card_h = strip_top - px(8) - card_top;
    g_swipe_up_min_y = strip_top - px(70);
    g_card_top = card_top;

    g_empty = lv_label_create(scr);
    lv_obj_set_width(g_empty, card_w);
    lv_label_set_text(g_empty, "Verses will appear here as you talk.\n\nSay a reference like \"John 3:16\", or just talk.");
    lv_obj_set_style_text_align(g_empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(g_empty, lv_color_hex(0x707070), 0);
    lv_obj_set_style_text_font(g_empty, ui::font(14), 0);
    lv_obj_set_pos(g_empty, kSide, card_top + card_h / 2 - px(30));

    g_card = lv_obj_create(scr);
    lv_obj_remove_style_all(g_card);
    lv_obj_set_pos(g_card, kSide, card_top);
    lv_obj_set_size(g_card, card_w, card_h);
    g_card_h = card_h;
    g_card_h_tall = strip_top + strip_h - card_top;
    lv_obj_set_scrollable(g_card, false);

    // Header row: reference (gold), reason (coloured by source, truncated
    // first), position. Bottom-aligned so the small text sits on the
    // reference's baseline.
    g_header = lv_obj_create(g_card);
    lv_obj_remove_style_all(g_header);
    lv_obj_set_size(g_header, card_w, px(30));
    lv_obj_set_flex_flow(g_header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(g_header, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(g_header, px(10), 0);
    lv_obj_set_scrollable(g_header, false);

    g_ref = lv_label_create(g_header);
    lv_label_set_long_mode(g_ref, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_style_text_font(g_ref, ui::font(24), 0);
    lv_obj_set_style_text_color(g_ref, lv_color_hex(0xF0C860), 0);

    g_reason = lv_label_create(g_header);
    lv_obj_set_flex_grow(g_reason, 1);
    lv_label_set_long_mode(g_reason, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_style_text_font(g_reason, ui::font(14), 0);
    lv_obj_set_height(g_reason, lv_font_get_line_height(ui::font(14)) + 3);  // one line
    lv_obj_set_style_pad_bottom(g_reason, px(3), 0);

    g_position = lv_label_create(g_header);
    lv_obj_set_style_text_font(g_position, ui::font(14), 0);
    lv_obj_set_style_text_color(g_position, lv_color_hex(0x707070), 0);
    lv_obj_set_style_pad_bottom(g_position, px(3), 0);

    g_verse_box = lv_obj_create(g_card);
    lv_obj_remove_style_all(g_verse_box);
    lv_obj_set_pos(g_verse_box, 0, kVerseTop);
    lv_obj_set_size(g_verse_box, card_w, card_h - kVerseTop);
    lv_obj_set_scroll_dir(g_verse_box, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_verse_box, LV_SCROLLBAR_MODE_ACTIVE);

    g_verse = lv_label_create(g_verse_box);
    lv_obj_set_width(g_verse, card_w - 6);
    lv_label_set_long_mode(g_verse, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_color(g_verse, lv_color_white(), 0);
    lv_obj_set_style_text_line_space(g_verse, 3, 0);

    lv_obj_set_hidden(g_card, true);
    lv_obj_add_event_cb(scr, on_gesture, LV_EVENT_GESTURE, nullptr);

    // Transcript strip: the last couple of lines, older text clipped off the top.
    lv_obj_t *area = g_strip = lv_obj_create(scr);
    lv_obj_remove_style_all(area);
    lv_obj_set_pos(area, kSide, strip_top);
    lv_obj_set_size(area, card_w, strip_h);
    lv_obj_set_scrollable(area, false);
    lv_obj_t *rule = g_strip_rule = lv_obj_create(scr);
    lv_obj_remove_style_all(rule);
    lv_obj_set_style_bg_opa(rule, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(rule, lv_color_hex(0x303030), 0);
    lv_obj_set_pos(rule, kSide, strip_top - px(5));
    lv_obj_set_size(rule, card_w, 1);

    g_spans = lv_spangroup_create(area);
    lv_obj_set_width(g_spans, BSP_LCD_H_RES - 2 * kSide);
    lv_obj_set_height(g_spans, LV_SIZE_CONTENT);
    lv_obj_set_style_text_font(g_spans, ui::font(14), 0);
    lv_obj_set_style_text_line_space(g_spans, 2, 0);

    g_final_span = lv_spangroup_add_span(g_spans);
    lv_style_set_text_color(lv_span_get_style(g_final_span), lv_color_hex(0xB0B0B0));
    g_interim_span = lv_spangroup_add_span(g_spans);
    lv_style_set_text_color(lv_span_get_style(g_interim_span), lv_color_hex(0x6C6C6C));
    lv_obj_align(g_spans, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    g_button = lv_button_create(scr);
    lv_obj_set_size(g_button, px(160), kButtonH);
    lv_obj_set_style_radius(g_button, kButtonH / 2, 0);
    lv_obj_set_style_shadow_width(g_button, 0, 0);
    lv_obj_align(g_button, LV_ALIGN_BOTTOM_MID, 0, -kButtonBottom);
    lv_obj_add_event_cb(g_button, on_button, LV_EVENT_CLICKED, nullptr);
    lv_obj_add_event_cb(g_button, on_button, LV_EVENT_PRESSED, nullptr);
    g_button_label = lv_label_create(g_button);
    lv_obj_set_style_text_font(g_button_label, ui::font(20), 0);
    lv_obj_set_style_text_color(g_button_label, lv_color_white(), 0);
    lv_obj_center(g_button_label);

#if CONFIG_KJV_BOARD_AMOLED_2_06
    ui_watch_build(scr);
    static bool press_hooked = false;
    if (!press_hooked && display_input()) {
        lv_indev_add_event_cb(display_input(), on_press, LV_EVENT_PRESSED, nullptr);
        press_hooked = true;
    }
#endif

    refresh(nullptr);
    lv_timer_create(refresh, 100, nullptr);
}
