#pragma once

// Boot chime through the board's speaker: two soft bell notes, synthesized
// (no audio file). Returns immediately; plays on its own task. Call before
// audio_start() so the shared I2S bus is set up from one task.
void chime_play();
