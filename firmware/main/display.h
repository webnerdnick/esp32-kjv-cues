#pragma once

#include "lvgl.h"

// Start LVGL, the panel and touch. Replaces bsp_display_start(): the BSP puts
// LVGL's 100-line draw buffer in PSRAM, so every flush needs a ~74 KB
// contiguous internal DMA bounce buffer — which fails once Wi-Fi/TLS have
// fragmented internal RAM. Here the draw buffer is smaller and allocated in
// DMA-capable internal RAM once, at boot.
lv_display_t *display_start();

// The touch input device (null if touch failed to start).
lv_indev_t *display_input();

// Panel on/off for screen sleep (brightness 0 + display off, which on AMOLED
// turns every pixel off). Call with the display lock held.
void display_set_on(bool on);
