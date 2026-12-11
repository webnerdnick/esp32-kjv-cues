#include "bible.h"

#include <string>

#include "esp_log.h"
#include "esp_partition.h"
#include "esp_timer.h"

static const char *TAG = "bible";

const kjv::BibleData *bible_open()
{
    static kjv::BibleData data;
    static bool opened = false;
    if (opened) return &data;

    const esp_partition_t *part =
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "bible");
    if (!part) {
        ESP_LOGE(TAG, "no 'bible' partition");
        return nullptr;
    }
    const void *ptr = nullptr;
    esp_partition_mmap_handle_t handle;
    const esp_err_t err =
        esp_partition_mmap(part, 0, part->size, ESP_PARTITION_MMAP_DATA, &ptr, &handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "mmap failed: %s", esp_err_to_name(err));
        return nullptr;
    }

    const int64_t t0 = esp_timer_get_time();
    std::string why;
    if (!data.open(static_cast<const uint8_t *>(ptr), part->size, &why)) {
        ESP_LOGE(TAG, "Bible data invalid: %s (run `idf.py bible-flash`)", why.c_str());
        esp_partition_munmap(handle);
        return nullptr;
    }
    const int64_t ms = (esp_timer_get_time() - t0) / 1000;
    ESP_LOGI(TAG, "loaded: %u verses, %u terms, %u topics (validated in %lld ms)",
             (unsigned)data.verse_count(), (unsigned)data.term_count(),
             (unsigned)data.topic_count(), ms);
    const int32_t j316 = data.verse_index(42, 3, 16);
    if (j316 >= 0) {
        const std::string_view t = data.verse_text(j316);
        ESP_LOGI(TAG, "John 3:16: %.*s", (int)t.size(), t.data());
    }
    opened = true;
    return &data;
}
