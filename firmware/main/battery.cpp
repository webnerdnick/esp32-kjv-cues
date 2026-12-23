#include "battery.h"

#include <cstdlib>
#include <mutex>

#include "bsp/esp-bsp.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"

static const char *TAG = "battery";

namespace {

// AXP2101 registers (as used by Lewis He's XPowersLib).
constexpr uint8_t kAddr = 0x34;
constexpr uint8_t kStatus1 = 0x00;     // bit 5 VBUS good, bit 3 battery present
constexpr uint8_t kStatus2 = 0x01;     // bits 6:5 01 charging, 10 discharging; bits 2:0 charger stage
constexpr uint8_t kGaugeCtrl = 0x18;   // bit 3: fuel gauge on
constexpr uint8_t kAdcCtrl = 0x30;     // bit 0: battery voltage ADC on
constexpr uint8_t kBatVolt = 0x34;     // 0x34 (high 6 bits) + 0x35: battery mV
constexpr uint8_t kBatDetect = 0x68;   // bit 0: battery detection on
constexpr uint8_t kPercent = 0xA4;     // fuel gauge 0-100
constexpr int kPollMs = 5000;

i2c_master_dev_handle_t g_dev;
std::mutex g_mu;
BatteryState g_state;  // guarded by g_mu

bool read(uint8_t reg, uint8_t *out, size_t n = 1)
{
    return i2c_master_transmit_receive(g_dev, &reg, 1, out, n, 50) == ESP_OK;
}

bool write(uint8_t reg, uint8_t value)
{
    const uint8_t buf[2] = {reg, value};
    return i2c_master_transmit(g_dev, buf, 2, 50) == ESP_OK;
}

// Switch a feature on if it's off; nothing else is changed.
void ensure_bit(uint8_t reg, uint8_t bit, const char *what)
{
    uint8_t v;
    if (!read(reg, &v)) return;
    if (v & (1u << bit)) return;
    if (write(reg, v | (1u << bit))) ESP_LOGI(TAG, "switched on the %s", what);
}

BatteryState sample()
{
    BatteryState s;
    uint8_t st1, st2;
    if (!read(kStatus1, &st1) || !read(kStatus2, &st2)) return s;
    s.present = st1 & (1u << 3);
    if (!s.present) return s;
    const int dir = (st2 >> 5) & 0x3;
    const int stage = st2 & 0x7;
    s.charging = dir == 1 && stage != 4;
    s.full = (st1 & (1u << 5)) && stage == 4;
    uint8_t pct;
    if (read(kPercent, &pct) && pct <= 100) s.percent = pct;
    uint8_t mv[2];
    if (read(kBatVolt, mv, 2)) s.millivolts = ((mv[0] & 0x3F) << 8) | mv[1];
    return s;
}

void battery_task(void *)
{
    BatteryState last;
    int logged_percent = -100;
    for (;;) {
        const BatteryState s = sample();
        {
            std::lock_guard<std::mutex> lock(g_mu);
            g_state = s;
        }
        // Log changes (and every 10% while discharging), not every poll.
        if (s.present != last.present || s.charging != last.charging || s.full != last.full ||
            (s.percent >= 0 && std::abs(s.percent - logged_percent) >= 10)) {
            if (s.present) {
                ESP_LOGI(TAG, "%d%%, %d mV, %s", s.percent, s.millivolts,
                         s.charging ? "charging" : s.full ? "full" : "on battery");
            } else {
                ESP_LOGI(TAG, "no battery");
            }
            logged_percent = s.percent;
        }
        last = s;
        vTaskDelay(pdMS_TO_TICKS(kPollMs));
    }
}

}  // namespace

void battery_start()
{
    i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
    if (!bus || i2c_master_probe(bus, kAddr, 50) != ESP_OK) {
        ESP_LOGW(TAG, "AXP2101 not found");
        return;
    }
    i2c_device_config_t cfg = {};
    cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    cfg.device_address = kAddr;
    cfg.scl_speed_hz = 400000;
    if (i2c_master_bus_add_device(bus, &cfg, &g_dev) != ESP_OK) {
        ESP_LOGW(TAG, "couldn't add the AXP2101");
        return;
    }
    uint8_t regs[4] = {};
    read(kStatus1, &regs[0]);
    read(kStatus2, &regs[1]);
    read(kGaugeCtrl, &regs[2]);
    read(kBatDetect, &regs[3]);
    ESP_LOGI(TAG, "AXP2101: status 0x%02X 0x%02X, gauge ctrl 0x%02X, detect 0x%02X", regs[0], regs[1], regs[2],
             regs[3]);
    ensure_bit(kBatDetect, 0, "battery detection");
    ensure_bit(kGaugeCtrl, 3, "fuel gauge");
    ensure_bit(kAdcCtrl, 0, "battery voltage reading");
    // No flash access: the stack can live in PSRAM.
    xTaskCreatePinnedToCoreWithCaps(battery_task, "battery", 3072, nullptr, 2, nullptr, 0, MALLOC_CAP_SPIRAM);
}

BatteryState battery_get()
{
    std::lock_guard<std::mutex> lock(g_mu);
    return g_state;
}
