#pragma once

#include <string>

// Device settings. For now these come from main/secrets.h (gitignored; copy
// secrets.h.example). A later phase replaces this with an on-device setup
// portal that stores them in NVS.
struct Settings {
    std::string wifi_ssid;
    std::string wifi_password;
    std::string soniox_key;
};

Settings settings_load();
