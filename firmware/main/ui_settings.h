#pragma once

// Settings and setup screens. Call with the display lock held.

// First-time setup (portal in setup mode): how to join the board's Wi-Fi
// and open the page, plus the result of saving.
void ui_setup_build();

// Settings screen over the main screen (hold BOOT 3 s, or swipe up from the
// bottom): current Wi-Fi and key, "Change from phone", "Reset Wi-Fi & key".
void ui_settings_open();
bool ui_settings_is_open();
