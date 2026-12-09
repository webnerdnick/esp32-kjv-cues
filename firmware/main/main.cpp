// Phase 0 skeleton: prove the toolchain, memory config and partition table.
// On first boot with the board this should report ~8MB PSRAM, 16MB flash
// and list the partitions from partitions.csv.

#include <cinttypes>
#include <cstdio>

#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_psram.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "kjv";

extern "C" void app_main(void)
{
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    ESP_LOGI(TAG, "KJV Cues firmware skeleton");
    ESP_LOGI(TAG, "chip: ESP32-S3 rev %d, %d cores", chip.revision, chip.cores);

    uint32_t flash_size = 0;
    esp_flash_get_size(nullptr, &flash_size);
    ESP_LOGI(TAG, "flash: %" PRIu32 " MB", flash_size / (1024 * 1024));
    ESP_LOGI(TAG, "psram: %u KB", (unsigned)(esp_psram_get_size() / 1024));
    ESP_LOGI(TAG, "free internal: %u KB, free psram: %u KB",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));

    esp_partition_iterator_t it =
        esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, nullptr);
    for (; it; it = esp_partition_next(it)) {
        const esp_partition_t *p = esp_partition_get(it);
        ESP_LOGI(TAG, "partition %-9s type %d sub 0x%02x @0x%06" PRIx32 " %" PRIu32 " KB",
                 p->label, p->type, p->subtype, p->address, p->size / 1024);
    }
    esp_partition_iterator_release(it);

    while (true) {
        vTaskDelay(pdMS_TO_TICKS(10000));
    }
}
