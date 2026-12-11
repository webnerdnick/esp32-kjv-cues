#pragma once

// Shared, thread-safe state that the Wi-Fi, audio and Soniox tasks write and
// the UI timer reads. Keeps LVGL calls confined to the LVGL task.

#include <cstdint>
#include <string>

enum class NetState { Off, Connecting, Connected, Failed };
enum class SttState { Off, Connecting, Listening, Reconnecting, Error };

struct LiveSnapshot {
    NetState net = NetState::Off;
    SttState stt = SttState::Off;
    std::string detail;       // short status/error text
    float level_db = -90.0f;  // mic RMS level, dBFS
    std::string final_text;   // tail of the committed transcript
    std::string interim_text; // current non-final tokens
    uint32_t text_version = 0;
    bool listening = false;
};

void live_init();
void live_set_net(NetState s, const char *detail = nullptr);
void live_set_stt(SttState s, const char *detail = nullptr);
void live_set_level(float db);
void live_set_listening(bool on);
void live_append_final(const std::string &text);
void live_set_interim(const std::string &text);
LiveSnapshot live_get();
