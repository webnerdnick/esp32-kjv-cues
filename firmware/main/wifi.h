#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "settings.h"

// Normal use: connect as a station and keep reconnecting. Status goes to
// live state.
void wifi_start(const Settings &s);

// Wait up to timeout_ms for an IP address. Returns true once connected.
bool wifi_wait_connected(uint32_t timeout_ms);
bool wifi_connected();
std::string wifi_ip();  // "" when not connected

// Setup: open our own access point (WPA2) at 192.168.4.1, alongside a
// station that only connects when asked (wifi_try_connect).
void wifi_start_setup_ap(const std::string &ssid, const std::string &password);
int wifi_ap_clients();

struct ApInfo {
    std::string ssid;
    int rssi;
    bool open;
};
// Blocking scan, strongest first, one entry per name.
std::vector<ApInfo> wifi_scan();

// Setup: try joining a network. Returns "" on success, else a short reason.
std::string wifi_try_connect(const std::string &ssid, const std::string &password, uint32_t timeout_ms);
