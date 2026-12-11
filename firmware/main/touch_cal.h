#pragma once

// Touch calibration. On this board the touch controller reports ~15% wider
// than the display, so every touch point goes through a per-axis
// scale + offset, fitted from nine taps and stored in NVS.

#include "lvgl.h"

// Wrap the input device's read callback so the correction applies to all of
// LVGL. Call once, with the display lock held.
void touch_cal_install(lv_indev_t *indev);

// Load a stored calibration. Returns false if none is stored.
bool touch_cal_load();

// True while a finger is on the screen (raw state, before correction).
bool touch_cal_touch_down();

// Show the nine-target calibration screen. Call with the display lock held.
// on_done runs (in the LVGL task, lock held) after the result is saved.
void touch_cal_start(void (*on_done)());
