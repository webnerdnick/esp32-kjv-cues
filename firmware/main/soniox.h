#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// Soniox real-time speech-to-text over a WebSocket. A port of src/asr/soniox.ts:
// final tokens arrive once, non-final tokens are resent each response as the
// current tail. Final tokens are buffered into a segment and handed on at each
// endpoint or sentence end, so a reference like "John 3:16" isn't split.

using SegmentSink = void (*)(const std::string &segment);

// Start connecting (call after Wi-Fi is up). Reconnects automatically,
// except after errors a retry won't fix (bad key, no credit).
void soniox_start(const std::string &api_key, SegmentSink on_segment);

// Stream a chunk of 16 kHz mono s16le audio. Dropped while not connected.
void soniox_send_pcm(const int16_t *samples, size_t count);
