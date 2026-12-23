#include "audio.h"

#include <cmath>

#include "bsp/esp-bsp.h"
#include "esp_codec_dev.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "live.h"

static const char *TAG = "audio";

namespace {

// Mic gain. Tuned on the bench; see the level log lines.
#if CONFIG_KJV_BOARD_AMOLED_2_06
constexpr float kMicGainDb = 30.0f;  // ES7210
#else
constexpr float kMicGainDb = 30.0f;  // ES8311
#endif

AudioSink g_sink;

void mic_task(void *)
{
    esp_codec_dev_handle_t mic = bsp_audio_codec_microphone_init();
    if (!mic) {
        ESP_LOGE(TAG, "microphone init failed");
        vTaskDelete(nullptr);
        return;
    }
    esp_codec_dev_sample_info_t fs = {};
    fs.bits_per_sample = 16;
    fs.channel = 1;
    fs.sample_rate = kAudioSampleRate;
    if (esp_codec_dev_open(mic, &fs) != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "microphone open failed");
        vTaskDelete(nullptr);
        return;
    }
    esp_codec_dev_set_in_gain(mic, kMicGainDb);
    ESP_LOGI(TAG, "mic open: %d Hz mono s16, gain %.1f dB", kAudioSampleRate, kMicGainDb);

    static int16_t buf[kAudioChunkSamples];
    int chunks = 0;
    float peak_db = -90.0f;
    while (true) {
        if (esp_codec_dev_read(mic, buf, sizeof(buf)) != ESP_CODEC_DEV_OK) {
            ESP_LOGW(TAG, "read failed");
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        double sum = 0;
        for (size_t i = 0; i < kAudioChunkSamples; i++) {
            sum += (double)buf[i] * buf[i];
        }
        const float rms = sqrt(sum / kAudioChunkSamples);
        const float db = rms > 0.5f ? 20.0f * log10f(rms / 32768.0f) : -90.0f;
        live_set_level(db);
        peak_db = db > peak_db ? db : peak_db;
        if (++chunks % 20 == 0) {  // every 2 s
            ESP_LOGI(TAG, "level: last %.1f dBFS, 2s peak %.1f dBFS", db, peak_db);
            peak_db = -90.0f;
        }
        if (g_sink) {
            g_sink(buf, kAudioChunkSamples);
        }
    }
}

}  // namespace

void audio_start(AudioSink sink)
{
    g_sink = sink;
    xTaskCreatePinnedToCore(mic_task, "mic", 4096, nullptr, 6, nullptr, 1);
}
