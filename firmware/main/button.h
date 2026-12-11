#pragma once

// The side BOOT button (GPIO0). It's only a strapping pin at reset (hold it
// while resetting to enter download mode); after boot it's a normal input.
// Each press calls on_press from the button task.
void button_start(void (*on_press)());
