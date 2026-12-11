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

void (*g_on_press)();

void button_task(void *)
{
    bool pressed = false;
    int stable = 0;
    while (true) {
        const bool now = gpio_get_level(kBootButton) == 0;
        if (now != pressed) {
            if (++stable >= kStableReads) {
                pressed = now;
                stable = 0;
                if (pressed) {
                    ESP_LOGI(TAG, "BOOT pressed");
                    if (g_on_press) g_on_press();
                }
            }
        } else {
            stable = 0;
        }
        vTaskDelay(pdMS_TO_TICKS(kPollMs));
    }
}

}  // namespace

void button_start(void (*on_press)())
{
    g_on_press = on_press;
    gpio_config_t cfg = {};
    cfg.pin_bit_mask = 1ULL << kBootButton;
    cfg.mode = GPIO_MODE_INPUT;
    cfg.pull_up_en = GPIO_PULLUP_ENABLE;
    ESP_ERROR_CHECK(gpio_config(&cfg));
    xTaskCreate(button_task, "button", 3072, nullptr, 4, nullptr);
}
