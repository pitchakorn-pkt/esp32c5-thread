/*
 * ESP32-C5 Thread + MQTT — Phase 7: BOOT button (GPIO28, active-low).
 *
 * Hold 5-10 s  -> RE-PROVISION (clear config, reboot into web setup)
 * Hold 10 s+   -> FACTORY RESET (wipe all NVS, reboot)
 * Fires on release, at the highest threshold reached.
 */

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BUTTON_EVENT_REPROVISION = 1, /* 5-10 s hold */
    BUTTON_EVENT_FACTORY_RESET = 2, /* 10 s+ hold */
} button_event_t;

typedef void (*button_event_cb_t)(button_event_t evt);

/* Start a background task polling the BOOT button; cb runs in that task. */
void button_init(button_event_cb_t cb);

#ifdef __cplusplus
}
#endif
