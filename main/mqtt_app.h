/*
 * ESP32-C5 Thread + MQTT — Phase 5: MQTT over Thread/NAT64.
 *
 * Connects to an IPv4 broker from the Thread mesh by synthesizing an IPv6
 * address via the OTBR's NAT64 prefix, then publishes telemetry + SHT40 JSON.
 */

#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Start the MQTT subsystem. Returns immediately; an internal poll waits for the
 * device to attach (role child/router/leader) before connecting to the broker. */
void mqtt_app_start(void);

/* True while the MQTT client has an active connection to the broker. */
bool mqtt_app_connected(void);

/* Publish one telemetry sample (SHT40 reading + device stats) to the pub topic.
 * No-op if not connected. Called by the sensor task so the SHT40 has a single
 * reader (no I2C contention). Pass valid=false if the SHT40 read failed. */
void mqtt_app_publish_reading(float temp_c, float rh_pct, bool valid);

#ifdef __cplusplus
}
#endif
