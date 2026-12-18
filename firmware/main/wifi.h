#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "settings.h"

// Normal use: join the strongest saved network (settings_networks) in
// range, and again whenever the connection drops. If none can be joined for
// give_up_after_ms, on_give_up runs once (in the Wi-Fi task). Status goes
// to live state.
void wifi_start(uint32_t give_up_after_ms, void (*on_give_up)());
std::string wifi_ssid();  // network joined, "" when not connected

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
