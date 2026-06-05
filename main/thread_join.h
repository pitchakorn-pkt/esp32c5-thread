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
 * @param pskd         Joiner pre-shared key (from config) used when no dataset
 *                     is stored and a fresh commissioning is needed.
 * @param force_clear  If true, erase the stored dataset first so the device
 *                     re-commissions via the Joiner (MQTT "rejoin" / Phase 1).
 */
void thread_join_start(const char *pskd, bool force_clear);
