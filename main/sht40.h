/*
 * ESP32-C5 Thread + MQTT — Phase 4: SHT40 temperature/humidity sensor.
 *
 * I2C bus on SDA=GPIO6 / SCL=GPIO7, sensor address 0x44.
 */

#pragma once

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Init the I2C master bus and probe the SHT40. ESP_OK if the sensor ACKs. */
esp_err_t sht40_init(void);

/* True once init succeeded and the driver is usable. */
bool sht40_present(void);

/* Trigger a high-precision measurement and return parsed values.
 * Blocks ~20 ms while the sensor converts. ESP_OK on success. */
esp_err_t sht40_read(float *temp_c, float *rh_pct);

#ifdef __cplusplus
}
#endif
