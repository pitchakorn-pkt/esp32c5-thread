/*
 * ESP32-C5 Thread + MQTT — OpenThread platform config
 *
 * ESP32-C5 has a native IEEE 802.15.4 radio (SOC_IEEE802154_SUPPORTED=y),
 * so we always use RADIO_MODE_NATIVE (no external RCP / UART radio).
 */

#pragma once

#include "esp_openthread_types.h"

#define ESP_OPENTHREAD_DEFAULT_RADIO_CONFIG() \
    {                                         \
        .radio_mode = RADIO_MODE_NATIVE,      \
    }

#define ESP_OPENTHREAD_DEFAULT_HOST_CONFIG()               \
    {                                                      \
        .host_connection_mode = HOST_CONNECTION_MODE_NONE, \
    }

#define ESP_OPENTHREAD_DEFAULT_PORT_CONFIG() \
    {                                        \
        .storage_partition_name = "nvs",     \
        .netif_queue_size = 10,              \
        .task_queue_size = 10,               \
    }
