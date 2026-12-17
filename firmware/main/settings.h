#pragma once

#include <string>

// Device settings: Wi-Fi and the Soniox key. Saved in NVS by the setup page
// (portal.cpp). Builds made with main/secrets.h use it as a default until
// something is saved on the device, or until the settings are reset.
struct Settings {
    std::string wifi_ssid;
    std::string wifi_password;
    std::string soniox_key;
    std::string anthropic_key;  // optional: Claude suggestions
};

Settings settings_load();
// Save all of it (empty password = open network, empty Anthropic key = none).
bool settings_save(const Settings &s);
// Forget everything, including the built-in secrets.h defaults; the next
// boot starts setup.
void settings_reset();

// One-shot request to boot into setup (used when the saved Wi-Fi no longer
// works, so changes can't be made over it).
void settings_request_setup();
bool settings_take_setup_request();

// "...abcd": enough to recognise a key, never the key.
std::string settings_key_hint(const std::string &key);

// Screen sleep: turn the screen off after a few idle minutes when not
// listening. A display preference, so "Reset Wi-Fi & key" keeps it.
bool settings_screen_sleep();
void settings_set_screen_sleep(bool on);

// Claude suggestions on/off (only matters when an Anthropic key is saved).
bool settings_claude();
void settings_set_claude(bool on);

// Pause on silence: end the Soniox session after a quiet stretch while
// listening, and reconnect when someone speaks (Soniox bills connected time).
bool settings_silence_pause();
void settings_set_silence_pause(bool on);

// Save transcripts to the microSD card (off until switched on).
bool settings_transcripts();
void settings_set_transcripts(bool on);

// Time zone as a POSIX TZ string ("CST6CDT,M3.2.0,M11.1.0") plus its name
// for display ("America/Chicago"). Set from the phone page, which works it
// out from the browser. Empty = not set yet (UTC).
std::string settings_tz();
std::string settings_tz_name();
void settings_set_tz(const std::string &posix, const std::string &name);
