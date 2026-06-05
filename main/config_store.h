/*
 * ESP32-C5 Thread + MQTT — Phase 7: provisioned config in NVS.
 *
 * Holds the MQTT broker + Thread Joiner PSKd entered via the web portal.
 * Topics are stored as bases; the device appends /<eui64> (pub) and /# (sub).
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char mqtt_uri[80];          /* e.g. "mqtt://5.223.80.173" */
    uint16_t mqtt_port;         /* e.g. 1884 */
    char mqtt_username[32];
    char mqtt_password[64];
    char mqtt_topic_pub[64];    /* base; pub = <pub>/<eui64> */
    char mqtt_topic_sub[64];    /* base; sub = <sub>/#       */
    char ot_pskd[33];           /* Thread Joiner PSKd (6-32 chars) */
    uint16_t publish_interval_s;
} app_config_t;

void config_default(app_config_t *out);
esp_err_t config_load(app_config_t *out);       /* fills defaults if unset */
esp_err_t config_save(const app_config_t *cfg); /* also marks provisioned */
bool config_is_provisioned(void);
esp_err_t config_reset(void);                   /* clears the config namespace */

/* Persisted "clear Thread dataset on next boot" flag (MQTT "rejoin" command). */
esp_err_t config_request_rejoin(void);
bool config_take_rejoin(void); /* returns + clears the flag */

#ifdef __cplusplus
}
#endif
