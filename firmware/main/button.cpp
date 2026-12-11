#include "button.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "button";

namespace {

constexpr gpio_num_t kBootButton = GPIO_NUM_0;  // active low
constexpr int kPollMs = 20;
constexpr int kStableReads = 3;  // 60 ms debounce
constexpr int kHoldMs = 3000;

void (*g_on_tap)();
void (*g_on_hold)();

void button_task(void *)
{
    bool pressed = false;
    bool held = false;  // hold already fired for this press
    int stable = 0;
    int down_ms = 0;
    while (true) {
        const bool now = gpio_get_level(kBootButton) == 0;
        if (now != pressed) {
            if (++stable >= kStableReads) {
                pressed = now;
                stable = 0;
                if (pressed) {
                    down_ms = 0;
                    held = false;
                } else if (!held) {
                    ESP_LOGI(TAG, "BOOT tapped");
                    if (g_on_tap) g_on_tap();
                }
            }
        } else {
            stable = 0;
            if (pressed && !held && (down_ms += kPollMs) >= kHoldMs) {
                held = true;
                ESP_LOGI(TAG, "BOOT held");
                if (g_on_hold) g_on_hold();
            }
        }
        vTaskDelay(pdMS_TO_TICKS(kPollMs));
    }
}

}  // namespace

void button_start(void (*on_tap)(), void (*on_hold)())
{
    g_on_tap = on_tap;
    g_on_hold = on_hold;
    gpio_config_t cfg = {};
    cfg.pin_bit_mask = 1ULL << kBootButton;
    cfg.mode = GPIO_MODE_INPUT;
    cfg.pull_up_en = GPIO_PULLUP_ENABLE;
    ESP_ERROR_CHECK(gpio_config(&cfg));
    xTaskCreate(button_task, "button", 3072, nullptr, 4, nullptr);
}
