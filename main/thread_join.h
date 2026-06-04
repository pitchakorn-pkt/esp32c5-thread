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
 * Start the Joiner. Must be called once after esp_openthread_start(), while the
 * device role is still "disabled" (CONFIG_OPENTHREAD_NETWORK_AUTO_START=n).
 *
 * @param clear_stale_dataset  If true, erase any persisted OpenThread network
 *                             info first (removes a leftover dataset from a
 *                             previous project so we always join fresh).
 */
void thread_join_start(bool clear_stale_dataset);
