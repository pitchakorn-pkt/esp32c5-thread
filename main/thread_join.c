/*
 * ESP32-C5 Thread + MQTT — Phase 1: Thread join via Joiner/PSKd.
 *
 * Flow:
 *   1. (optional) erase stale persisted dataset      [done while role=disabled]
 *   2. otIp6SetEnabled(true) + otJoinerStart(PSKd)
 *   3. joiner success  -> otThreadSetEnabled(true)
 *   4. role -> child/router -> validate Extended PAN ID == target
 *        match    -> otThreadSetRouterEligible(false)   (iron rule #6: AFTER join)
 *        mismatch -> ERROR log, do NOT trust (LED red comes in Phase 3)
 *
 * Locking (iron rule #7): OpenThread APIs must hold the esp_openthread lock,
 * EXCEPT inside OpenThread callbacks where the stack already holds it.
 */

#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"

#include "esp_openthread.h"
#include "esp_openthread_lock.h"

#include "openthread/error.h"
#include "openthread/instance.h"
#include "openthread/ip6.h"
#include "openthread/joiner.h"
#include "openthread/link.h"
#include "openthread/thread.h"
#include "openthread/thread_ftd.h"

#include "thread_join.h"

static const char *TAG = "thread_join";

/* PSKd must match the OTBR commissioner: `commissioner joiner add <eui64> THREAD12` */
#define JOINER_PSKD "THREAD12"

/*
 * Phase 1 only: force a clean join every boot.
 * Set to 0 for Phase 2 (persist dataset in NVS and auto-rejoin on boot).
 */
#define THREAD_FORCE_CLEAR 1

/* Iron rule #4: the only network we trust — extpanid 10adf4da3d0ec446 (OTBR_L). */
static const otExtendedPanId TARGET_EXTPANID = {
    .m8 = {0x10, 0xad, 0xf4, 0xda, 0x3d, 0x0e, 0xc4, 0x46},
};

static void extpanid_to_str(const otExtendedPanId *id, char out[17])
{
    for (int i = 0; i < OT_EXT_PAN_ID_SIZE; i++) {
        snprintf(out + i * 2, 3, "%02x", id->m8[i]);
    }
}

/* Callback context: stack lock already held — do NOT acquire it again. */
static void validate_attached_network(otInstance *inst)
{
    const otExtendedPanId *cur = otThreadGetExtendedPanId(inst);
    char cur_str[17];
    extpanid_to_str(cur, cur_str);

    if (memcmp(cur->m8, TARGET_EXTPANID.m8, OT_EXT_PAN_ID_SIZE) == 0) {
        ESP_LOGI(TAG, "extpanid OK (%s) — attached to target OTBR_L", cur_str);
        /* Iron rule #6: only AFTER a successful join, stop being router-eligible
         * so we never spin up our own partition if we lose the parent. */
        otError err = otThreadSetRouterEligible(inst, false);
        ESP_LOGI(TAG, "router-eligible=false: %s", otThreadErrorToString(err));
    } else {
        /* Iron rule #4: wrong network -> log ERROR, do not trust this dataset.
         * Phase 3 adds the fast red LED blink here. */
        ESP_LOGE(TAG, "extpanid MISMATCH: got %s, want 10adf4da3d0ec446 — NOT trusted", cur_str);
    }
}

/* Callback context: stack lock already held. */
static void on_state_changed(otChangedFlags flags, void *ctx)
{
    if ((flags & OT_CHANGED_THREAD_ROLE) == 0) {
        return;
    }
    otInstance *inst = esp_openthread_get_instance();
    otDeviceRole role = otThreadGetDeviceRole(inst);
    ESP_LOGI(TAG, "role -> %s", otThreadDeviceRoleToString(role));

    if (role == OT_DEVICE_ROLE_CHILD || role == OT_DEVICE_ROLE_ROUTER ||
        role == OT_DEVICE_ROLE_LEADER) {
        validate_attached_network(inst);
    }
}

/* Callback context: stack lock already held. */
static void on_joiner_complete(otError err, void *ctx)
{
    otInstance *inst = esp_openthread_get_instance();
    if (err != OT_ERROR_NONE) {
        ESP_LOGE(TAG, "joiner failed: %s — is OTBR_L commissioner up + joiner added?",
                 otThreadErrorToString(err));
        return;
    }
    ESP_LOGI(TAG, "joiner success — enabling Thread");
    otError e = otThreadSetEnabled(inst, true);
    if (e != OT_ERROR_NONE) {
        ESP_LOGE(TAG, "otThreadSetEnabled failed: %s", otThreadErrorToString(e));
    }
}

void thread_join_start(bool clear_stale_dataset)
{
    otInstance *inst = esp_openthread_get_instance();
    if (inst == NULL) {
        ESP_LOGE(TAG, "OpenThread instance not ready");
        return;
    }

    esp_openthread_lock_acquire(portMAX_DELAY);

    if (clear_stale_dataset) {
        /* Safe only while role is disabled (network auto-start off). */
        otError e = otInstanceErasePersistentInfo(inst);
        ESP_LOGW(TAG, "cleared stale persistent info: %s", otThreadErrorToString(e));
    }

    otError e = otSetStateChangedCallback(inst, on_state_changed, NULL);
    if (e != OT_ERROR_NONE) {
        ESP_LOGE(TAG, "otSetStateChangedCallback: %s", otThreadErrorToString(e));
    }

    e = otIp6SetEnabled(inst, true);
    if (e != OT_ERROR_NONE) {
        ESP_LOGE(TAG, "otIp6SetEnabled: %s", otThreadErrorToString(e));
    }

    ESP_LOGI(TAG, "starting joiner (PSKd=%s)", JOINER_PSKD);
    e = otJoinerStart(inst, JOINER_PSKD, NULL, "Espressif", "esp32c5", "1.0", NULL,
                      on_joiner_complete, NULL);
    if (e != OT_ERROR_NONE) {
        ESP_LOGE(TAG, "otJoinerStart failed: %s", otThreadErrorToString(e));
    }

    esp_openthread_lock_release();
}
