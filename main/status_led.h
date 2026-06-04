/*
 * ESP32-C5 Thread + MQTT — Phase 3: RGB status LED (WS2812 on GPIO27).
 *
 * Colour per Thread role:
 *   disabled = red, detached = yellow, child = orange, router = green,
 *   leader = blue.  (Phase 5 will override to green on MQTT connected.)
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "openthread/thread.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 1 = run status_led_selftest() at boot (LED colour calibration aid; delays boot).
 * 0 = production: LED just follows the Thread role. */
#define STATUS_LED_SELFTEST 0

esp_err_t status_led_init(void);

/* Walk through all role colours once (red->yellow->orange->green->blue),
 * naming each in the log. Lets a human calibrate the similar yellow/orange. */
void status_led_selftest(void);

/* Set the LED to the colour mapped to the given Thread role.
 * No-op while a manual override is active (see status_led_manual). */
void status_led_set_role(otDeviceRole role);

/* Raw colour set. No-op while a manual override is active. */
void status_led_set_color(uint8_t r, uint8_t g, uint8_t b);

/* Manual override: force the LED on (white) or off, ignoring role/status updates
 * until status_led_auto() is called. Driven by the MQTT "led" command. */
void status_led_manual(bool on);

/* Leave manual override; subsequent role/status updates take effect again. */
void status_led_auto(void);

#ifdef __cplusplus
}
#endif
