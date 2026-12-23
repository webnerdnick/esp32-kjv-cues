#include "board.h"

#include <cinttypes>

#include "bsp/esp-bsp.h"
#include "driver/i2c_master.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_psram.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "board";

namespace {

struct KnownDevice {
    uint8_t addr;
    const char *name;
};

#if CONFIG_KJV_BOARD_AMOLED_2_06
constexpr KnownDevice kKnown[] = {
    {0x15, "CST820 touch"},
    {0x18, "ES8311 audio codec (speaker)"},
    {0x34, "AXP2101 power management"},
    {0x38, "FT3168/FT6146 touch"},
    {0x40, "ES7210 microphone ADC"},
    {0x51, "PCF85063 RTC"},
    {0x6B, "QMI8658 IMU"},
};
#else
constexpr KnownDevice kKnown[] = {
    {0x15, "CST816/CST820 touch (newer revision)"},
    {0x18, "ES8311 audio codec"},
    {0x20, "TCA9554 IO expander"},
    {0x34, "AXP2101 power management"},
    {0x38, "FT3168 touch (original revision)"},
    {0x51, "PCF85063 RTC"},
    {0x6B, "QMI8658 IMU"},
};
#endif

const char *known_name(uint8_t addr)
{
    for (const auto &d : kKnown) {
        if (d.addr == addr) {
            return d.name;
        }
    }
    return "unknown";
}

#if CONFIG_KJV_BOARD_AMOLED_1_8
// TCA9554 outputs (from Waveshare's board_variant example).
constexpr uint32_t kExpLcdReset = IO_EXPANDER_PIN_NUM_0;
constexpr uint32_t kExpPanelPower = IO_EXPANDER_PIN_NUM_1;
constexpr uint32_t kExpTouchReset = IO_EXPANDER_PIN_NUM_2;
constexpr uint32_t kExpSdCs = IO_EXPANDER_PIN_NUM_7;

// Power-cycle and reset the panel and touch controller. The BSP doesn't do
// this, so after a software reset (e.g. right after flashing) the panel can
// be left in a state where it ignores the init sequence until it's replugged.
void reset_panel_and_touch()
{
    esp_io_expander_handle_t exp = bsp_io_expander_init();
    if (!exp) {
        ESP_LOGW(TAG, "TCA9554 not available; skipping panel reset");
        return;
    }
    const uint32_t outputs = kExpLcdReset | kExpPanelPower | kExpTouchReset | kExpSdCs;
    ESP_ERROR_CHECK(esp_io_expander_set_dir(exp, outputs, IO_EXPANDER_OUTPUT));
    ESP_ERROR_CHECK(esp_io_expander_set_level(exp, kExpLcdReset | kExpPanelPower | kExpTouchReset, 0));
    ESP_ERROR_CHECK(esp_io_expander_set_level(exp, kExpSdCs, 1));
    vTaskDelay(pdMS_TO_TICKS(20));
    ESP_ERROR_CHECK(esp_io_expander_set_level(exp, outputs, 1));
    vTaskDelay(pdMS_TO_TICKS(150));
    ESP_LOGI(TAG, "panel and touch reset via TCA9554");
}
#else
// The 2.06 has no IO expander: the BSP resets the panel on its own pin.
void reset_panel_and_touch() {}
#endif

}  // namespace

void board_log_system_info()
{
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    ESP_LOGI(TAG, "chip: ESP32-S3 rev %d, %d cores", chip.revision, chip.cores);

    uint32_t flash_size = 0;
    esp_flash_get_size(nullptr, &flash_size);
    ESP_LOGI(TAG, "flash: %" PRIu32 " MB, psram: %u KB", flash_size / (1024 * 1024),
             (unsigned)(esp_psram_get_size() / 1024));

    esp_partition_iterator_t it =
        esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, nullptr);
    for (; it; it = esp_partition_next(it)) {
        const esp_partition_t *p = esp_partition_get(it);
        ESP_LOGI(TAG, "partition %-9s @0x%06" PRIx32 " %" PRIu32 " KB", p->label, p->address,
                 p->size / 1024);
    }
    esp_partition_iterator_release(it);
}

const char *board_init()
{
    ESP_ERROR_CHECK(bsp_i2c_init());
    reset_panel_and_touch();
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();

    bool has_ft3168 = false, has_cst = false;
    int found = 0;
    for (uint8_t addr = 0x08; addr < 0x78; addr++) {
        if (i2c_master_probe(bus, addr, 50) == ESP_OK) {
            ESP_LOGI(TAG, "i2c 0x%02X  %s", addr, known_name(addr));
            found++;
            has_ft3168 |= addr == 0x38;
            has_cst |= addr == 0x15;
        }
    }
    ESP_LOGI(TAG, "i2c scan: %d device(s)", found);

#if CONFIG_KJV_BOARD_AMOLED_2_06
    const char *rev = has_ft3168 ? "2.06: CO5300 + FT touch" : has_cst ? "2.06: CO5300 + CST820" : "2.06: touch not found";
#else
    const char *rev = has_ft3168 ? "SH8601 + FT3168 (original)"
                      : has_cst  ? "CO5300 + CST816 (newer)"
                                 : "touch not found";
#endif
    ESP_LOGI(TAG, "board revision: %s", rev);
    return rev;
}
