/*
 * ESP32-C5 Thread + MQTT — Phase 1: Thread join via Joiner/PSKd.
 *
 * Joins the target OpenThread network (OTBR_L) using the commissioner/Joiner
 * (PSKd) flow, then validates the Extended PAN ID before treating the join as
 * trusted. See CLAUDE.md iron rules #3/#4/#6/#7.
 */

#pragma once

#include <stdbool.h>

/*
 * Bring Thread online. Call once after esp_openthread_start(), while the device
 * role is still "disabled" (CONFIG_OPENTHREAD_NETWORK_AUTO_START=n).
 *
 * Behaviour (Phase 2):
 *   - dataset already in NVS -> re-attach from it, no commissioner needed
 *   - no dataset             -> run the Joiner (PSKd) to commission fresh
 * In both cases the Extended PAN ID is validated after attach (iron rule #4).
 *
 * Set THREAD_FORCE_CLEAR=1 in thread_join.c to wipe NVS and force a fresh join
 * every boot (Phase 1 debug behaviour).
 *
 * @param pskd  Joiner pre-shared key (from provisioned config) used when no
 *              dataset is stored yet and a fresh commissioning is needed.
 */
void thread_join_start(const char *pskd);
