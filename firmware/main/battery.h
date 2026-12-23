#pragma once

// Battery state from the AXP2101 power chip (both boards have one).

struct BatteryState {
    bool present = false;   // a battery is connected
    bool charging = false;  // charging now
    bool full = false;      // on USB, charge finished
    int percent = -1;       // 0-100 from the chip's fuel gauge, -1 = unknown
    int millivolts = 0;
};

// Starts a background task that reads the chip every few seconds.
// Call after board_init (I2C is up).
void battery_start();
BatteryState battery_get();
