#pragma once

// Phone setup page for Wi-Fi and the Soniox key.
//
// Setup mode (first boot, after a reset, or on request): the board runs its
// own Wi-Fi network; joining it pops up the page (captive portal). Saving
// tests the Wi-Fi credentials before storing them, then restarts.
//
// LAN mode (from the settings screen while connected): the same page on the
// board's address on your network, guarded by a PIN shown on the screen.

#include <cstdint>
#include <string>

#include "settings.h"

enum class PortalMode { Off, Setup, Lan };
enum class PortalState { Idle, Testing, Done, Failed };

struct PortalInfo {
    PortalMode mode = PortalMode::Off;
    PortalState state = PortalState::Idle;
    std::string ap_ssid;      // setup mode
    std::string ap_password;  // setup mode
    std::string url;          // "http://192.168.4.1/"
    std::string pin;          // LAN mode
    std::string message;      // result of the last save
    int clients = 0;          // phones on the setup network
};

void portal_start_setup(const Settings &current);
bool portal_start_lan(const Settings &current);  // false if not on Wi-Fi
void portal_stop();
PortalInfo portal_info();
