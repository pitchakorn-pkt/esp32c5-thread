/*
 * ESP32-C5 Thread + MQTT — external LED on GPIO25 (plain digital on/off).
 *
 * Separate from the WS2812 status LED (GPIO27): this one is a discrete LED the
 * user wires up, controlled remotely via the MQTT "led" command.
 */

#pragma once

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Configure GPIO25 as an output, driven low (LED off). */
esp_err_t ext_led_init(void);

/* Drive the external LED on or off. */
void ext_led_set(bool on);

/* Current state. */
bool ext_led_get(void);

#ifdef __cplusplus
}
#endif
