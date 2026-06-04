/*
 * ESP32-C5 Thread + MQTT
 * Phase 0 — Skeleton: bring up OpenThread + CLI, print device identity (EUI64, role).
 *
 * Network stays stopped here (CONFIG_OPENTHREAD_NETWORK_AUTO_START=n);
 * explicit Joiner-based join arrives in Phase 1.
 */

#include <stdio.h>
#include <string.h>

#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_vfs_eventfd.h"
#include "nvs_flash.h"

#include "esp_openthread.h"
#include "esp_openthread_lock.h"
#include "esp_openthread_netif_glue.h"
#include "esp_openthread_types.h"
#include "esp_ot_config.h"
#include "ot_examples_common.h"
#include "ext_led.h"
#include "mqtt_app.h"
#include "sht40.h"
#include "status_led.h"
#include "thread_join.h"

#include "openthread/instance.h"
#include "openthread/link.h"
#include "openthread/thread.h"

static const char *TAG = "c5_thread";

/* Log the factory-assigned EUI64 (expected: d0cf13feffe36a2c) and current Thread role. */
static void log_device_identity(void)
{
    otInstance *inst = esp_openthread_get_instance();
    if (inst == NULL) {
        ESP_LOGE(TAG, "OpenThread instance not ready");
        return;
    }

    otExtAddress eui64;
    otDeviceRole role;

    esp_openthread_lock_acquire(portMAX_DELAY);
    otLinkGetFactoryAssignedIeeeEui64(inst, &eui64);
    role = otThreadGetDeviceRole(inst);
    esp_openthread_lock_release();

    char eui_str[17];
    for (int i = 0; i < OT_EXT_ADDRESS_SIZE; i++) {
        snprintf(eui_str + i * 2, 3, "%02x", eui64.m8[i]);
    }

    ESP_LOGI(TAG, "EUI64=%s role=%s", eui_str, otThreadDeviceRoleToString(role));
}

// Phase 4: read the SHT40 periodically and log it (MQTT publish arrives in Phase 5).
static void sensor_task(void *arg)
{
    const TickType_t period = pdMS_TO_TICKS(5000);
    while (true) {
        float t = 0, rh = 0;
        esp_err_t err = sht40_read(&t, &rh);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "SHT40: %.2f C, %.2f %%RH", t, rh);
        } else {
            ESP_LOGW(TAG, "SHT40 read failed: 0x%x", err);
        }
        // Single SHT40 reader: hand the sample to MQTT (no-op until connected).
        mqtt_app_publish_reading(t, rh, err == ESP_OK);
        vTaskDelay(period);
    }
}

void app_main(void)
{
    // eventfds used by: netif, OT task queue, radio driver
    esp_vfs_eventfd_config_t eventfd_config = {
        .max_fds = 3,
    };

    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_vfs_eventfd_register(&eventfd_config));

    status_led_init();
    ext_led_init(); // external LED on GPIO25 (MQTT-controlled)
#if STATUS_LED_SELFTEST
    status_led_selftest(); // LED calibration aid; off by default (delays boot)
#endif
    status_led_set_role(OT_DEVICE_ROLE_DISABLED); // red until Thread comes up

#if CONFIG_OPENTHREAD_CLI
    ot_console_start();
#endif

    static esp_openthread_config_t config = {
        .netif_config = ESP_NETIF_DEFAULT_OPENTHREAD(),
        .platform_config = {
            .radio_config = ESP_OPENTHREAD_DEFAULT_RADIO_CONFIG(),
            .host_config = ESP_OPENTHREAD_DEFAULT_HOST_CONFIG(),
            .port_config = ESP_OPENTHREAD_DEFAULT_PORT_CONFIG(),
        },
    };

    ESP_ERROR_CHECK(esp_openthread_start(&config));

    log_device_identity();

    // Bring Thread online: auto-rejoin from NVS if a dataset exists, else run Joiner.
    thread_join_start();
    ESP_LOGI(TAG, "Thread bring-up requested, waiting for attach");

    // Phase 4: bring up the SHT40 and start periodic sensor reads.
    if (sht40_init() == ESP_OK) {
        xTaskCreate(sensor_task, "sensor", 4096, NULL, 3, NULL);
    } else {
        ESP_LOGW(TAG, "SHT40 init failed — sensor task not started");
    }

    // Phase 5: MQTT over NAT64 — connects once attached, then sensor_task publishes.
    mqtt_app_start();
}
