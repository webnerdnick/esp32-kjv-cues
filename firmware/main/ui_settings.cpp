#include "ui_settings.h"
#include "ui_scale.h"

#include <string>

#include "bsp/esp-bsp.h"
#include "esp_system.h"
#include "lvgl.h"
#include "portal.h"
#include "screen_sleep.h"
#include "display_link.h"
#include "soniox.h"
#include "transcript.h"
#include "ota.h"
#include "suggest.h"
#include "settings.h"
#include "wifi.h"

namespace {

// Same safe insets as the main screen: invisible edge, rounded corners, and
// touch that stops ~40 px from the bottom.
using ui::px;
constexpr int kSide = px(20);
constexpr int kTop = px(18);
constexpr int kButtonH = px(52);
constexpr int kButtonBottom = ui::kButtonBottom;
constexpr int kQrSize = px(170);

constexpr uint32_t kGold = 0xF0C860;
constexpr uint32_t kDim = 0x9A9A9A;

lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text = "")
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, text);
    return l;
}

lv_obj_t *button(lv_obj_t *parent, const char *text, uint32_t color, lv_event_cb_t cb,
                 int width = BSP_LCD_H_RES - 2 * kSide - 20)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, width, kButtonH);
    lv_obj_set_style_radius(b, kButtonH / 2, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(color), 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
    lv_obj_t *l = label(b, ui::font(20), 0xFFFFFF, text);
    lv_obj_center(l);
    return b;
}

lv_obj_t *qr(lv_obj_t *parent, int size = kQrSize)
{
    lv_obj_t *q = lv_qrcode_create(parent);
    lv_qrcode_set_size(q, size);
    lv_qrcode_set_dark_color(q, lv_color_black());
    lv_qrcode_set_light_color(q, lv_color_white());
    // White border = quiet zone, so phone cameras pick it up on black.
    lv_obj_set_style_border_color(q, lv_color_white(), 0);
    lv_obj_set_style_border_width(q, px(8), 0);
    return q;
}

void set_qr(lv_obj_t *q, std::string &shown, const std::string &data)
{
    if (data == shown) return;
    shown = data;
    lv_qrcode_update(q, data.data(), data.size());
}

uint32_t state_color(PortalState s)
{
    switch (s) {
    case PortalState::Done: return 0x80E080;
    case PortalState::Failed: return 0xFF7060;
    default: return 0xD0D0D0;
    }
}

// ---- setup screen ------------------------------------------------------------------

struct {
    lv_obj_t *step;
    lv_obj_t *qr;
    std::string qr_data;
    lv_obj_t *details;
    lv_obj_t *status;
} g_setup;

void setup_refresh(lv_timer_t *)
{
    const PortalInfo p = portal_info();
    const bool joined = p.clients > 0 || p.state != PortalState::Idle;
    if (!joined) {
        lv_label_set_text(g_setup.step, "1. On your phone, scan to join\nthe device's Wi-Fi");
        set_qr(g_setup.qr, g_setup.qr_data, "WIFI:T:WPA;S:" + p.ap_ssid + ";P:" + p.ap_password + ";;");
        lv_label_set_text_fmt(g_setup.details, "Network  %s\nPassword  %s", p.ap_ssid.c_str(),
                              p.ap_password.c_str());
    } else {
        lv_label_set_text(g_setup.step, "2. The setup page should open.\nIf it doesn't, scan this:");
        set_qr(g_setup.qr, g_setup.qr_data, p.url);
        lv_label_set_text_fmt(g_setup.details, "or open  %s", p.url.c_str());
    }
    lv_label_set_text(g_setup.status, p.message.c_str());
    lv_obj_set_style_text_color(g_setup.status, lv_color_hex(state_color(p.state)), 0);
}

// ---- settings screen ------------------------------------------------------------

struct {
    lv_obj_t *screen;
    lv_obj_t *main_screen;
    lv_obj_t *menu;    // info + buttons
    lv_obj_t *phone;   // QR + PIN while the LAN page is up
    lv_obj_t *qr;
    std::string qr_data;
    lv_obj_t *url;
    lv_obj_t *pin;
    lv_obj_t *status;
    lv_obj_t *reset_label;
    lv_timer_t *timer;
    lv_timer_t *reset_timer;
    bool reset_armed;
    lv_obj_t *fw_hint;
    lv_obj_t *fw_button;
    lv_obj_t *fw_button_label;
    lv_timer_t *fw_timer;
    lv_obj_t *link_hint;
} g_set;

void settings_close()
{
    portal_stop();
    if (g_set.timer) lv_timer_delete(g_set.timer);
    if (g_set.reset_timer) lv_timer_delete(g_set.reset_timer);
    if (g_set.fw_timer) lv_timer_delete(g_set.fw_timer);
    lv_obj_t *old = g_set.screen;
    lv_obj_t *main = g_set.main_screen;
    g_set = {};
    lv_screen_load(main);
    lv_obj_delete(old);
}

void on_back(lv_event_t *)
{
    settings_close();
}

void settings_refresh(lv_timer_t *)
{
    const PortalInfo p = portal_info();
    if (p.mode != PortalMode::Lan) return;
    set_qr(g_set.qr, g_set.qr_data, p.url);
    // Big and short: "192.168.1.235" is what gets typed into a phone.
    std::string addr = p.url;
    if (addr.rfind("http://", 0) == 0) addr.erase(0, 7);
    if (!addr.empty() && addr.back() == '/') addr.pop_back();
    lv_label_set_text(g_set.url, addr.c_str());
    lv_label_set_text_fmt(g_set.pin, "PIN  %s", p.pin.c_str());
    lv_label_set_text(g_set.status, p.message.c_str());
    lv_obj_set_style_text_color(g_set.status, lv_color_hex(state_color(p.state)), 0);
}

void on_change(lv_event_t *)
{
    if (!wifi_connected()) {
        // The saved Wi-Fi isn't working here: restart into setup mode.
        settings_request_setup();
        esp_restart();
    }
    if (!portal_start_lan(settings_load())) return;
    lv_obj_set_hidden(g_set.menu, true);
    lv_obj_set_hidden(g_set.phone, false);
    settings_refresh(nullptr);
    g_set.timer = lv_timer_create(settings_refresh, 300, nullptr);
}

void disarm_reset(lv_timer_t *)
{
    g_set.reset_armed = false;
    g_set.reset_timer = nullptr;
    lv_label_set_text(g_set.reset_label, "Reset all");
}

void on_reset(lv_event_t *)
{
    if (!g_set.reset_armed) {
        // Two taps, so a stray touch can't wipe the settings.
        g_set.reset_armed = true;
        lv_label_set_text(g_set.reset_label, "Tap again");
        g_set.reset_timer = lv_timer_create(disarm_reset, 4000, nullptr);
        lv_timer_set_repeat_count(g_set.reset_timer, 1);
        return;
    }
    settings_reset();
    esp_restart();
}

void on_sleep_switch(lv_event_t *e)
{
    screen_sleep_set_enabled(lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED));
}

void on_silence_switch(lv_event_t *e)
{
    const bool on = lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED);
    soniox_set_silence_pause(on);
    settings_set_silence_pause(on);
}

void on_transcript_switch(lv_event_t *e)
{
    transcript_set_enabled(lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED));
}

void on_claude_switch(lv_event_t *e)
{
    suggest_set_claude(lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED));
}

void on_link_switch(lv_event_t *e)
{
    display_link_set_enabled(lv_obj_has_state(lv_event_get_target_obj(e), LV_STATE_CHECKED));
}

void fw_refresh(lv_timer_t *)
{
    if (g_set.link_hint) lv_label_set_text(g_set.link_hint, display_link_status().c_str());
    const OtaInfo o = ota_info();
    const char *button = nullptr;  // hidden while busy
    char hint[80];
    switch (o.state) {
    case OtaState::Idle:
        snprintf(hint, sizeof(hint), "%s", ota_running_version());
        button = "Check";
        break;
    case OtaState::Checking:
        snprintf(hint, sizeof(hint), "Checking for updates...");
        break;
    case OtaState::UpToDate:
        snprintf(hint, sizeof(hint), "%s is the latest", ota_running_version());
        button = "Check";
        break;
    case OtaState::Available:
        snprintf(hint, sizeof(hint), "%s available (now %s)", o.latest.c_str(), ota_running_version());
        button = "Update";
        break;
    case OtaState::Downloading:
        snprintf(hint, sizeof(hint), "Downloading %s: %d%%", o.latest.c_str(), o.percent);
        break;
    case OtaState::Restarting:
        snprintf(hint, sizeof(hint), "Installed. Restarting...");
        break;
    case OtaState::Failed:
        snprintf(hint, sizeof(hint), "%s", o.message.c_str());
        button = "Retry";
        break;
    }
    lv_label_set_text(g_set.fw_hint, hint);
    lv_obj_set_hidden(g_set.fw_button, button == nullptr);
    if (button) lv_label_set_text(g_set.fw_button_label, button);
    lv_obj_set_style_bg_color(g_set.fw_button, lv_color_hex(o.state == OtaState::Available ? 0x2E7D32 : 0x2E5E9E), 0);
}

void on_fw_button(lv_event_t *)
{
    if (ota_info().state == OtaState::Available) {
        ota_install();
    } else {
        ota_check();
    }
    fw_refresh(nullptr);
}

// A row with a title, a hint underneath and a switch on the right.
lv_obj_t *switch_row(lv_obj_t *parent, int y, const char *title, const char *hint, bool on, lv_event_cb_t cb)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, BSP_LCD_H_RES - 2 * kSide - px(20), px(44));
    lv_obj_align(row, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_set_scrollable(row, false);
    lv_obj_t *t = label(row, ui::font(20), 0xFFFFFF, title);
    lv_obj_align(t, LV_ALIGN_LEFT_MID, px(8), px(-9));
    lv_obj_t *h = label(row, ui::font(14), kDim, hint);
    lv_obj_align(h, LV_ALIGN_LEFT_MID, px(8), px(13));
    lv_obj_t *sw = lv_switch_create(row);
    lv_obj_set_size(sw, px(64), px(34));
    lv_obj_align(sw, LV_ALIGN_RIGHT_MID, px(-4), 0);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0x2E7D32), (lv_style_selector_t)LV_PART_INDICATOR | LV_STATE_CHECKED);
    if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, nullptr);
    return sw;
}

}  // namespace

void ui_setup_build()
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_clean(scr);
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_scrollable(scr, false);

    lv_obj_t *title = label(scr, ui::font(24), kGold, "Set up KJV Cues");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, kTop + 4);

    g_setup.step = label(scr, ui::font(14), 0xFFFFFF);
    lv_obj_set_style_text_align(g_setup.step, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(g_setup.step, LV_ALIGN_TOP_MID, 0, kTop + px(40));

    g_setup.qr = qr(scr);
    g_setup.qr_data.clear();
    lv_obj_align(g_setup.qr, LV_ALIGN_TOP_MID, 0, kTop + px(84));

    g_setup.details = label(scr, ui::font(20), 0xFFFFFF);
    lv_obj_set_style_text_align(g_setup.details, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(g_setup.details, LV_ALIGN_TOP_MID, 0, kTop + px(84) + kQrSize + px(26));

    g_setup.status = label(scr, ui::font(14), 0xD0D0D0);
    lv_obj_set_width(g_setup.status, BSP_LCD_H_RES - 2 * kSide);
    lv_label_set_long_mode(g_setup.status, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(g_setup.status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(g_setup.status, LV_ALIGN_BOTTOM_MID, 0, -kButtonBottom);

    setup_refresh(nullptr);
    lv_timer_create(setup_refresh, 300, nullptr);
}

bool ui_settings_is_open()
{
    return g_set.screen != nullptr;
}

void ui_settings_open()
{
    if (g_set.screen) return;
    g_set.main_screen = lv_screen_active();
    lv_obj_t *scr = g_set.screen = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_scrollable(scr, false);

    lv_obj_t *title = label(scr, ui::font(24), kGold, "Settings");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, kTop + 4);

    lv_obj_t *back = button(scr, LV_SYMBOL_LEFT "  Back", 0x404040, on_back);
    lv_obj_align(back, LV_ALIGN_BOTTOM_MID, 0, -kButtonBottom);

    // Menu: what's set, and the two actions.
    g_set.menu = lv_obj_create(scr);
    lv_obj_remove_style_all(g_set.menu);
    // Ends above the Back button so it can't take its touches.
    lv_obj_set_size(g_set.menu, BSP_LCD_H_RES, BSP_LCD_V_RES - kButtonBottom - kButtonH - px(4) - (kTop + px(44)));
    lv_obj_set_pos(g_set.menu, 0, kTop + px(44));
    // Scrolls when the settings outgrow it. Ends above Back, so it can't
    // take that button's touches.
    lv_obj_set_scroll_dir(g_set.menu, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_set.menu, LV_SCROLLBAR_MODE_ON);
    lv_obj_set_style_pad_bottom(g_set.menu, px(12), 0);

    const Settings s = settings_load();
    const std::string ip = wifi_ip();
    lv_obj_t *info = label(g_set.menu, ui::font(14), kDim);
    lv_obj_set_width(info, BSP_LCD_H_RES - 2 * kSide);
    lv_label_set_long_mode(info, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(info, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(info, px(4), 0);
    const std::string joined = wifi_ssid();
    const size_t saved = settings_networks().size();
    char wifi[96];
    if (!joined.empty()) {
        snprintf(wifi, sizeof(wifi), "%s  %s  (%u saved)", joined.c_str(), ip.c_str(), (unsigned)saved);
    } else {
        snprintf(wifi, sizeof(wifi), "not connected  (%u saved)", (unsigned)saved);
    }
    lv_label_set_text_fmt(info, "Wi-Fi: %s\nSoniox key: %s\nAnthropic key: %s", wifi,
                          settings_key_hint(s.soniox_key).c_str(),
                          s.anthropic_key.empty() ? "none" : settings_key_hint(s.anthropic_key).c_str());
    lv_obj_align(info, LV_ALIGN_TOP_MID, 0, 0);

    // Side by side, to leave room for the switches.
    const int half = (BSP_LCD_H_RES - 2 * kSide - px(30)) / 2;
    lv_obj_t *change = button(g_set.menu, "Phone setup", 0x2E5E9E, on_change, half);
    lv_obj_align(change, LV_ALIGN_TOP_MID, -(half + px(10)) / 2, px(66));

    lv_obj_t *reset = button(g_set.menu, "Reset all", 0x7A2828, on_reset, half);
    lv_obj_align(reset, LV_ALIGN_TOP_MID, (half + px(10)) / 2, px(66));
    g_set.reset_label = lv_obj_get_child(reset, 0);

    // Rows 44 px tall, 18 px apart; extra room before Firmware.
    constexpr int kRows = px(66) + kButtonH + px(18);
    constexpr int kStep = px(62);
    switch_row(g_set.menu, kRows, "Screen sleep", "Off after 3 min idle", screen_sleep_enabled(), on_sleep_switch);
    switch_row(g_set.menu, kRows + kStep, "Pause on silence", "Disconnects after 15 s quiet", soniox_silence_pause(),
               on_silence_switch);

    const ClaudeState claude = suggest_claude_state();
    const char *claude_hint = claude == ClaudeState::NoKey         ? "Add an Anthropic key from a phone"
                              : claude == ClaudeState::KeyRejected ? "Key rejected: check it, then switch on"
                                                                   : "Haiku picks verses by meaning";
    lv_obj_t *claude_sw = switch_row(g_set.menu, kRows + 2 * kStep, "Claude suggestions", claude_hint,
                                     claude == ClaudeState::On, on_claude_switch);
    if (claude == ClaudeState::NoKey) lv_obj_add_state(claude_sw, LV_STATE_DISABLED);

    switch_row(g_set.menu, kRows + 3 * kStep, "Save transcripts",
               transcript_card_present() ? "One file a day on the microSD card" : "No microSD card found",
               transcript_enabled(), on_transcript_switch);

    // Send to a 7" display (ESP-NOW); the hint shows the link as it changes.
    lv_obj_t *link_sw = switch_row(g_set.menu, kRows + 4 * kStep, "Send to 7\" display",
                                   display_link_status().c_str(), display_link_enabled(), on_link_switch);
    g_set.link_hint = lv_obj_get_child(lv_obj_get_parent(link_sw), 1);
    lv_label_set_long_mode(g_set.link_hint, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(g_set.link_hint, BSP_LCD_H_RES - 2 * kSide - px(20) - px(8) - px(76));

    // Firmware: version, and a button to check for / install an update.
    lv_obj_t *fw = lv_obj_create(g_set.menu);
    lv_obj_remove_style_all(fw);
    lv_obj_set_size(fw, BSP_LCD_H_RES - 2 * kSide - px(20), px(44));
    lv_obj_align(fw, LV_ALIGN_TOP_MID, 0, kRows + 5 * kStep + px(16));
    lv_obj_set_scrollable(fw, false);
    lv_obj_t *fw_title = label(fw, ui::font(20), 0xFFFFFF, "Firmware");
    lv_obj_align(fw_title, LV_ALIGN_LEFT_MID, px(8), px(-9));
    g_set.fw_hint = label(fw, ui::font(14), kDim);
    lv_obj_set_width(g_set.fw_hint, BSP_LCD_H_RES - 2 * kSide - px(20) - px(8) - px(104));
    lv_label_set_long_mode(g_set.fw_hint, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_align(g_set.fw_hint, LV_ALIGN_LEFT_MID, px(8), px(13));
    g_set.fw_button = lv_button_create(fw);
    lv_obj_set_size(g_set.fw_button, px(96), px(38));
    lv_obj_set_style_radius(g_set.fw_button, px(19), 0);
    lv_obj_set_style_shadow_width(g_set.fw_button, 0, 0);
    lv_obj_align(g_set.fw_button, LV_ALIGN_RIGHT_MID, px(-2), 0);
    lv_obj_add_event_cb(g_set.fw_button, on_fw_button, LV_EVENT_CLICKED, nullptr);
    g_set.fw_button_label = label(g_set.fw_button, ui::font(14), 0xFFFFFF, "Check");
    lv_obj_center(g_set.fw_button_label);
    fw_refresh(nullptr);
    g_set.fw_timer = lv_timer_create(fw_refresh, 300, nullptr);

    // Phone panel: shown once the LAN page is up.
    g_set.phone = lv_obj_create(scr);
    lv_obj_remove_style_all(g_set.phone);
    lv_obj_set_size(g_set.phone, BSP_LCD_H_RES, BSP_LCD_V_RES - kButtonBottom - kButtonH - px(4) - (kTop + px(40)));
    lv_obj_set_pos(g_set.phone, 0, kTop + px(40));
    lv_obj_set_scrollable(g_set.phone, false);
    lv_obj_set_clickable(g_set.phone, false);
    lv_obj_set_hidden(g_set.phone, true);

    // A smaller QR code than first-time setup, to fit the address and PIN
    // in large type underneath. 286 px tall: QR 20-176, address 182-217,
    // PIN 220-264, status 268-285.
    constexpr int kLanQr = px(140);
    lv_obj_t *hint = label(g_set.phone, ui::font(14), kDim, "Scan on a phone on the same Wi-Fi:");
    lv_obj_align(hint, LV_ALIGN_TOP_MID, 0, 0);
    g_set.qr = qr(g_set.phone, kLanQr);
    lv_obj_align(g_set.qr, LV_ALIGN_TOP_MID, 0, px(20));
    g_set.url = label(g_set.phone, ui::font(32), 0xFFFFFF);
    lv_obj_align(g_set.url, LV_ALIGN_TOP_MID, 0, px(20) + kLanQr + px(16) + px(6));
    g_set.pin = label(g_set.phone, ui::font(40), kGold);
    lv_obj_align(g_set.pin, LV_ALIGN_TOP_MID, 0, px(220));
    g_set.status = label(g_set.phone, ui::font(14), 0xD0D0D0);
    lv_obj_align(g_set.status, LV_ALIGN_TOP_MID, 0, px(268));

    lv_screen_load(scr);
}
