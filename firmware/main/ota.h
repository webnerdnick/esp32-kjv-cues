#pragma once

#include <string>

// Firmware updates over Wi-Fi from the project's GitHub releases.
//
// Each release carries manifest.json (version, firmware URL, size, SHA-256)
// next to kjv_cues.bin. The device reads the manifest from the latest
// release, and on request downloads the firmware into the OTA slot it isn't
// running from, checks it, and restarts into it. A new version must call
// ota_mark_good() once it has proven itself (screen up, Wi-Fi joined);
// if it crashes or hangs before that, the bootloader goes back to the
// previous version at the next reset.

enum class OtaState { Idle, Checking, UpToDate, Available, Downloading, Restarting, Failed };

struct OtaInfo {
    OtaState state = OtaState::Idle;
    std::string latest;   // "v1.3.0" once checked
    int percent = 0;      // while downloading
    std::string message;  // failure reason
};

// "v1.2.0" (or a dev build's "v1.2.0-3-gabc1234").
const char *ota_running_version();

// Mark a freshly installed version good, cancelling the rollback. Does
// nothing on a version that's already been accepted.
void ota_mark_good();

// Both run in the background; watch ota_info().
void ota_check();
void ota_install();  // after a check found an update
OtaInfo ota_info();
