#pragma once

#include <cstddef>
#include <cstdint>

// Microphone capture: 16 kHz, mono, signed 16-bit PCM (what Soniox expects),
// in 100 ms chunks. Each chunk goes to the sink; the RMS level goes to live
// state for the on-screen meter.

constexpr int kAudioSampleRate = 16000;
constexpr size_t kAudioChunkSamples = kAudioSampleRate / 10;

using AudioSink = void (*)(const int16_t *samples, size_t count);

void audio_start(AudioSink sink);
