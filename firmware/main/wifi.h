#pragma once

#include <cstdint>

#include "settings.h"

// Connect as a station and keep reconnecting. Status goes to live state.
void wifi_start(const Settings &s);

// Wait up to timeout_ms for an IP address. Returns true once connected.
bool wifi_wait_connected(uint32_t timeout_ms);
