#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Transcripts on the microSD card: one file a day (/sdcard/kjv/YYYY-MM-DD.txt)
// with a timestamped line per finished sentence and each verse that came up.
// Lines are written as they arrive, so pulling the card loses at most one.

// Read the setting, mount the card, start the writer task.
void transcript_start();

void transcript_set_enabled(bool on);
bool transcript_enabled();
bool transcript_card_present();

// Called as listening starts/stops, for each finished sentence, and for each
// verse shown.
void transcript_listening(bool on);
void transcript_text(const std::string &text);
void transcript_verse(const std::string &label, const std::string &why, const std::string &text);

struct TranscriptFile {
    std::string name;  // "2026-12-13.txt"
    uint32_t size;
};
// Newest first. Empty when there's no card.
std::vector<TranscriptFile> transcript_files();
// Stream a file from transcript_files() to `sink` in chunks, holding the card
// so the writer waits meanwhile. False if there's no such file or the sink
// fails.
using TranscriptSink = bool (*)(const char *data, size_t len, void *ctx);
bool transcript_send(const std::string &name, TranscriptSink sink, void *ctx);
