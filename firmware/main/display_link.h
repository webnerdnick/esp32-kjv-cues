#pragma once

// Send to a 7" display: this board keeps listening and transcribing, and
// sends what it hears to a KJV Cues 7" display (Waveshare ESP32-S3-Touch-LCD-7)
// over ESP-NOW, which finds verses and shows the whole chapter. Protocol in
// link_proto.h. Both boards must be on the same Wi-Fi network.
//
// Switched on in Settings. Switching it on pairs with the first display
// heard and remembers it, so it never sends to anyone else's; switch off and
// on again to pair with a different one. The display's Listen / Stop button
// controls this board.

#include <string>

// Call once Wi-Fi is started (ESP-NOW shares its radio).
void display_link_start();

bool display_link_enabled();
void display_link_set_enabled(bool on);  // saves; on = pair afresh

// "Off" / "Looking for a 7\" display..." / "Linked: 7\" display (a1b2c3)" /
// "Paired display (a1b2c3) not in range".
std::string display_link_status();
bool display_link_connected();

// A committed sentence (call from the Soniox segment callback).
void display_link_segment(const std::string &text);
