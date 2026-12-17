#pragma once

#include <string>

// Wall-clock time for transcripts: internet time (SNTP) once Wi-Fi is up,
// shown in the time zone saved from the phone page.

// Apply the saved time zone and start SNTP (call once Wi-Fi is connected).
void clock_start();
// True once the time has been set from the internet.
bool clock_valid();
// Save and apply a time zone from the phone page. Ignores malformed input.
bool clock_set_tz(const std::string &posix, const std::string &name);
