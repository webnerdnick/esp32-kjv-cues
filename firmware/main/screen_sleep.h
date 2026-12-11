#pragma once

// Screen sleep: when enabled, the screen turns off after kSleepAfterMs with
// no touch, no BOOT press, not listening and no settings page open. A touch
// or BOOT tap wakes it; that touch/tap only wakes (it doesn't press
// whatever is under the finger or toggle listening).

constexpr int kSleepAfterMs = 3 * 60 * 1000;

// Start the idle check (LVGL timer). Call with the display lock held.
void screen_sleep_start();

void screen_sleep_set_enabled(bool on);  // saves the preference
bool screen_sleep_enabled();
bool screen_asleep();

// Wake if asleep; returns true if it was asleep. Counts as activity either
// way. Call with the display lock held.
bool screen_wake();
