#pragma once

// Board bring-up: system info, panel/touch reset via the TCA9554, I2C scan.

void board_log_system_info();

// Initialises I2C, resets the panel and touch, scans the bus.
// Returns a short description of the detected board revision.
const char *board_init();
