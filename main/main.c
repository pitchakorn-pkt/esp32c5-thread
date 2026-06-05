/*
 * ESP32-C5 Thread + MQTT — main / boot flow.
 *
 * First boot (unprovisioned): Wi-Fi SoftAP + web portal to enter broker + PSKd,
 * then reboot. Provisioned: load config -> OpenThread join -> SHT40 -> MQTT.
 * BOOT button: hold 5-10s = re-provision, 10s+ = factory reset.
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
#include "esp_system.h"
#include "esp_vfs_eventfd.h"
#include "nvs_flash.h"

#include "esp_openthread.h"
#include "esp_openthread_lock.h"
#include "esp_openthread_netif_glue.h"
#include "esp_openthread_types.h"
#include "esp_ot_config.h"
#include "ot_examples_common.h"

#include "button.h"
#include "config_store.h"
#include "ext_led.h"
#include "mqtt_app.h"
#include "sht40.h"
#include "status_led.h"
#include "thread_join.h"
#include "web_provisioning.h"

#include "openthread/instance.h"
#include "openthread/link.h"
#include "openthread/thread.h"

static const char *TAG = "c5_thread";
static uint32_t s_publish_ms = 5000;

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

// Single SHT40 reader: read periodically, log, hand to MQTT (no-op until connected).
static void sensor_task(void *arg)
{
    const TickType_t period = pdMS_TO_TICKS(s_publish_ms);
    while (true) {
        float t = 0, rh = 0;
        esp_err_t err = sht40_read(&t, &rh);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "SHT40: %.2f C, %.2f %%RH", t, rh);
        } else {
            ESP_LOGW(TAG, "SHT40 read failed: 0x%x", err);
        }
        mqtt_app_publish_reading(t, rh, err == ESP_OK);
        vTaskDelay(period);
    }
}

// BOOT button: re-provision (clear config) or factory reset (wipe all NVS).
static void on_button(button_event_t evt)
{
    if (evt == BUTTON_EVENT_FACTORY_RESET) {
        ESP_LOGW(TAG, "FACTORY RESET -> erase all NVS + reboot");
        nvs_flash_erase();
    } else { // BUTTON_EVENT_REPROVISION
        ESP_LOGW(TAG, "RE-PROVISION -> clear config + reboot into web setup");
        config_reset();
    }
    vTaskDelay(pdMS_TO_TICKS(300));
    esp_restart();
}

static void nvs_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

void app_main(void)
{
    nvs_init();
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    ESP_ERROR_CHECK(esp_netif_init());

    status_led_init();
    ext_led_init();             // external LED on GPIO25 (MQTT-controlled)
    button_init(on_button);     // BOOT button: re-provision / factory reset

    // First boot / after reset: run Wi-Fi web provisioning (never returns; reboots).
    if (!config_is_provisioned()) {
        status_led_set_color(0, 0, 40); // blue = setup mode
        ESP_LOGW(TAG, "not provisioned -> web setup (connect Wi-Fi 'ESP32C5-Setup-*')");
        web_provisioning_run();
        return; // unreachable
    }

    app_config_t cfg;
    config_load(&cfg);
    s_publish_ms = (uint32_t)cfg.publish_interval_s * 1000U;

    status_led_set_role(OT_DEVICE_ROLE_DISABLED); // red until Thread comes up

    // OpenThread bring-up (eventfds: netif, OT task queue, radio driver).
    esp_vfs_eventfd_config_t eventfd_config = {.max_fds = 3};
    ESP_ERROR_CHECK(esp_vfs_eventfd_register(&eventfd_config));

#if CONFIG_OPENTHREAD_CLI
    ot_console_start();
#endif

    static esp_openthread_config_t ot_config = {
        .netif_config = ESP_NETIF_DEFAULT_OPENTHREAD(),
        .platform_config = {
            .radio_config = ESP_OPENTHREAD_DEFAULT_RADIO_CONFIG(),
            .host_config = ESP_OPENTHREAD_DEFAULT_HOST_CONFIG(),
            .port_config = ESP_OPENTHREAD_DEFAULT_PORT_CONFIG(),
        },
    };
    ESP_ERROR_CHECK(esp_openthread_start(&ot_config));
    log_device_identity();

    // Auto-rejoin from NVS if a dataset exists, else run the Joiner with the PSKd.
    // An MQTT "rejoin" command sets a flag so we clear the dataset and join fresh.
    bool force_clear = config_take_rejoin();
    if (force_clear) {
        ESP_LOGW(TAG, "rejoin requested -> clearing dataset before join");
    }
    thread_join_start(cfg.ot_pskd, force_clear);
    ESP_LOGI(TAG, "Thread bring-up requested, waiting for attach");

    if (sht40_init() != ESP_OK) {
        ESP_LOGW(TAG, "SHT40 init failed — telemetry will report null temp/rh");
    }
    // Always run the publish task so the device stays visible on MQTT (role/stats)
    // even if the SHT40 is missing — sensor fields just become null.
    xTaskCreate(sensor_task, "sensor", 4096, NULL, 3, NULL);

    mqtt_app_start(&cfg); // connects after Thread attach, then sensor_task publishes
}
