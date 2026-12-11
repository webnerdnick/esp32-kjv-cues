#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// Soniox real-time speech-to-text over a WebSocket. A port of src/asr/soniox.ts:
// final tokens arrive once, non-final tokens are resent each response as the
// current tail. Final tokens are buffered into a segment and handed on at each
// endpoint or sentence end, so a reference like "John 3:16" isn't split.

using SegmentSink = void (*)(const std::string &segment);

// Set up the client (call after Wi-Fi is up). Connects only while listening;
// reconnects automatically except after errors a retry won't fix (bad key,
// no credit), which switch listening off.
void soniox_start(const std::string &api_key, SegmentSink on_segment);

// Start/stop listening (the on-screen button). Stopping ends the Soniox
// session so no transcription time is used while paused. Starts paused.
void soniox_set_listening(bool on);
bool soniox_is_listening();

// Pause on silence: while listening, end the session after a quiet stretch
// and reconnect when voice returns. The last second before the voice is
// buffered, so the first words aren't lost while reconnecting.
void soniox_set_silence_pause(bool on);
bool soniox_silence_pause();

// Stream a chunk of 16 kHz mono s16le audio. Dropped while not connected.
void soniox_send_pcm(const int16_t *samples, size_t count);
