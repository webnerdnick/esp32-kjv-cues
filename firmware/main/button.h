#pragma once

// The side BOOT button (GPIO0). It's only a strapping pin at reset (hold it
// while resetting to enter download mode); after boot it's a normal input.
// A tap calls on_tap when released; holding it 3 s calls on_hold once
// (and no tap). Both run on the button task.
void button_start(void (*on_tap)(), void (*on_hold)());
