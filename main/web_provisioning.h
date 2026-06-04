/*
 * ESP32-C5 Thread + MQTT — Phase 7: Wi-Fi SoftAP web provisioning.
 *
 * First-boot setup: opens a Wi-Fi AP + captive portal where the user enters the
 * MQTT broker and Thread PSKd. Saves to NVS and reboots. Blocks until then.
 */

#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Run SoftAP + HTTP form + captive DNS. Reboots after a valid save (never returns). */
esp_err_t web_provisioning_run(void);

#ifdef __cplusplus
}
#endif
