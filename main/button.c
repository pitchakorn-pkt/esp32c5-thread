/*
 * ESP32-C5 Thread + MQTT — Phase 7: BOOT button (GPIO28, active-low).
 */

#include "button.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define BTN_GPIO       28
#define POLL_MS        50
#define REPROVISION_MS 5000
#define RESET_MS       10000

static const char *TAG = "button";
static button_event_cb_t s_cb;

static void button_task(void *arg)
{
    gpio_config_t io = {
        .pin_bit_mask = 1ULL << BTN_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io);

    bool last = gpio_get_level(BTN_GPIO) != 0; /* released = high */
    uint32_t press_start = 0;
    bool pressed = false, hit_reprov = false, hit_reset = false;

    while (1) {
        uint32_t t = xTaskGetTickCount() * portTICK_PERIOD_MS;
        bool now = gpio_get_level(BTN_GPIO) != 0;

        if (now != last) {
            if (!now) { /* pressed (active-low) */
                pressed = true;
                press_start = t;
                hit_reprov = hit_reset = false;
                ESP_LOGI(TAG, "BOOT pressed");
            } else if (pressed) { /* released */
                ESP_LOGI(TAG, "BOOT released after %lu ms", (unsigned long)(t - press_start));
                pressed = false;
                if (hit_reset && s_cb) {
                    s_cb(BUTTON_EVENT_FACTORY_RESET);
                } else if (hit_reprov && s_cb) {
                    s_cb(BUTTON_EVENT_REPROVISION);
                }
            }
            last = now;
        }

        if (pressed) {
            uint32_t held = t - press_start;
            if (!hit_reset && held >= RESET_MS) {
                hit_reset = true;
                ESP_LOGW(TAG, "held %lu ms — release for FACTORY RESET", (unsigned long)held);
            } else if (!hit_reprov && held >= REPROVISION_MS) {
                hit_reprov = true;
                ESP_LOGW(TAG, "held %lu ms — release for RE-PROVISION (keep holding for reset)",
                         (unsigned long)held);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
}

void button_init(button_event_cb_t cb)
{
    s_cb = cb;
    xTaskCreate(button_task, "btn", 4096, NULL, 5, NULL);
    ESP_LOGI(TAG, "button task started (GPIO%d)", BTN_GPIO);
}
