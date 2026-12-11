#include "chime.h"

#include <cmath>
#include <cstdint>

#include "bsp/esp-bsp.h"
#include "esp_codec_dev.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "chime";

namespace {

constexpr int kRate = 16000;      // same as the mic: the I2S bus is shared
constexpr float kSeconds = 1.4f;
constexpr int kVolume = 55;       // codec output volume, 0-100
constexpr float kPeak = 0.28f;    // of full scale, leaves headroom

struct Note {
    float start_s;
    float freq;
};
// G5 then C6: a rising fourth, gentle rather than alert-like.
constexpr Note kNotes[] = {{0.0f, 783.99f}, {0.16f, 1046.5f}};

esp_codec_dev_handle_t g_speaker;

// A soft bell: fundamental plus a quieter octave and an inharmonic partial,
// each decaying exponentially (higher partials faster), with a 4 ms attack
// so it doesn't click.
float bell(float t, float f)
{
    if (t < 0) return 0;
    const float attack = std::min(1.0f, t / 0.004f);
    const float w = 2.0f * (float)M_PI * f * t;
    return attack * (1.00f * std::exp(-t / 0.45f) * std::sin(w) +
                     0.30f * std::exp(-t / 0.20f) * std::sin(2.0f * w) +
                     0.12f * std::exp(-t / 0.10f) * std::sin(2.76f * w));
}

void chime_task(void *)
{
    const int n = (int)(kRate * kSeconds);
    auto *pcm = static_cast<int16_t *>(heap_caps_malloc(n * sizeof(int16_t), MALLOC_CAP_SPIRAM));
    if (pcm) {
        for (int i = 0; i < n; i++) {
            const float t = (float)i / kRate;
            float v = 0;
            for (const Note &note : kNotes) v += bell(t - note.start_s, note.freq);
            // Fade the last 100 ms to silence.
            const float tail = std::min(1.0f, (kSeconds - t) / 0.1f);
            pcm[i] = (int16_t)(v * tail * kPeak / 1.4f * 32767.0f);
        }
        esp_codec_dev_write(g_speaker, pcm, n * sizeof(int16_t));
        heap_caps_free(pcm);
    }
    // Mute rather than close: closing the speaker also disables the I2S bus
    // the microphone shares, and the mic stops reading.
    esp_codec_dev_set_out_mute(g_speaker, true);
    vTaskDelete(nullptr);
}

}  // namespace

void chime_play()
{
    g_speaker = bsp_audio_codec_speaker_init();
    if (!g_speaker) {
        ESP_LOGW(TAG, "no speaker codec");
        return;
    }
    esp_codec_dev_sample_info_t fs = {};
    fs.bits_per_sample = 16;
    fs.channel = 1;
    fs.sample_rate = kRate;
    if (esp_codec_dev_open(g_speaker, &fs) != ESP_CODEC_DEV_OK) {
        ESP_LOGW(TAG, "speaker open failed");
        return;
    }
    esp_codec_dev_set_out_vol(g_speaker, kVolume);
    xTaskCreatePinnedToCore(chime_task, "chime", 4096, nullptr, 5, nullptr, 1);
}
