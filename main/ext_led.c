/*
 * ESP32-C5 Thread + MQTT — external LED on GPIO25 (plain digital on/off).
 */

#include "ext_led.h"

#include "driver/gpio.h"
#include "esp_log.h"

#define EXT_LED_GPIO GPIO_NUM_25

static const char *TAG = "ext_led";
static bool s_on;

esp_err_t ext_led_init(void)
{
    gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << EXT_LED_GPIO,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "gpio_config GPIO%d failed: 0x%x", EXT_LED_GPIO, err);
        return err;
    }
    s_on = false;
    gpio_set_level(EXT_LED_GPIO, 0);
    ESP_LOGI(TAG, "external LED ready on GPIO%d (off)", EXT_LED_GPIO);
    return ESP_OK;
}

void ext_led_set(bool on)
{
    s_on = on;
    gpio_set_level(EXT_LED_GPIO, on ? 1 : 0);
    ESP_LOGI(TAG, "external LED %s (GPIO%d)", on ? "ON" : "OFF", EXT_LED_GPIO);
}

bool ext_led_get(void)
{
    return s_on;
}
