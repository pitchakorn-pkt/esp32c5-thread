/*
 * ESP32-C5 Thread + MQTT — Phase 3: RGB status LED (WS2812 on GPIO27).
 */

#include "status_led.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led_strip.h"

#define STATUS_LED_GPIO 27

static const char *TAG = "status_led";
static led_strip_handle_t s_strip = NULL;
static bool s_manual = false; /* true = MQTT "led" override active; ignore role/status */

static void led_write(uint8_t r, uint8_t g, uint8_t b)
{
    if (s_strip == NULL) {
        return;
    }
    led_strip_set_pixel(s_strip, 0, r, g, b);
    led_strip_refresh(s_strip);
}

esp_err_t status_led_init(void)
{
    led_strip_config_t strip_config = {
        .strip_gpio_num = STATUS_LED_GPIO,
        .max_leds = 1,
    };
    led_strip_rmt_config_t rmt_config = {
        .resolution_hz = 10 * 1000 * 1000, /* 10 MHz */
        .flags.with_dma = false,
    };

    esp_err_t err = led_strip_new_rmt_device(&strip_config, &rmt_config, &s_strip);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "led_strip init failed on GPIO %d: 0x%x", STATUS_LED_GPIO, err);
        s_strip = NULL;
        return err;
    }
    led_strip_clear(s_strip);
    ESP_LOGI(TAG, "RGB LED ready on GPIO %d", STATUS_LED_GPIO);
    return ESP_OK;
}

void status_led_selftest(void)
{
    const struct {
        const char *name;
        otDeviceRole role;
    } steps[] = {
        {"RED    (disabled)", OT_DEVICE_ROLE_DISABLED},
        {"YELLOW (detached)", OT_DEVICE_ROLE_DETACHED},
        {"ORANGE (child)", OT_DEVICE_ROLE_CHILD},
        {"GREEN  (router)", OT_DEVICE_ROLE_ROUTER},
        {"BLUE   (leader)", OT_DEVICE_ROLE_LEADER},
    };
    const int rounds = 1;
    const int hold_ms = 1200;
    ESP_LOGI(TAG, "LED self-test: %d rounds, %d ms each colour", rounds, hold_ms);
    for (int r = 0; r < rounds; r++) {
        ESP_LOGI(TAG, "  round %d/%d", r + 1, rounds);
        for (int i = 0; i < (int)(sizeof(steps) / sizeof(steps[0])); i++) {
            ESP_LOGI(TAG, "    -> %s", steps[i].name);
            status_led_set_role(steps[i].role);
            vTaskDelay(pdMS_TO_TICKS(hold_ms));
        }
    }
}

void status_led_set_color(uint8_t r, uint8_t g, uint8_t b)
{
    if (s_manual) {
        return; /* manual override wins until status_led_auto() */
    }
    led_write(r, g, b);
}

void status_led_manual(bool on)
{
    s_manual = true;
    led_write(on ? 40 : 0, on ? 40 : 0, on ? 40 : 0); /* white on / off */
    ESP_LOGI(TAG, "manual override: LED %s", on ? "ON" : "OFF");
}

void status_led_auto(void)
{
    s_manual = false;
    ESP_LOGI(TAG, "manual override cleared (back to status colours)");
}

void status_led_set_role(otDeviceRole role)
{
    switch (role) {
    case OT_DEVICE_ROLE_DISABLED:
        status_led_set_color(30, 0, 0); /* red */
        break;
    case OT_DEVICE_ROLE_DETACHED:
        status_led_set_color(30, 30, 0); /* yellow */
        break;
    case OT_DEVICE_ROLE_CHILD:
        status_led_set_color(30, 15, 0); /* orange */
        break;
    case OT_DEVICE_ROLE_ROUTER:
        status_led_set_color(0, 30, 0); /* green */
        break;
    case OT_DEVICE_ROLE_LEADER:
        status_led_set_color(0, 0, 30); /* blue */
        break;
    default:
        status_led_set_color(30, 0, 30); /* magenta = unexpected */
        break;
    }
}
