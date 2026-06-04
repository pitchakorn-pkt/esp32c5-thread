/*
 * ESP32-C5 Thread + MQTT — Phase 7: captive-portal DNS.
 *
 * Minimal DNS server (UDP:53) that answers every A query with one IPv4 address,
 * so a phone's captive-portal probe resolves to the AP and pops the setup page.
 */

#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Answer every A query with answer_ipv4_be (network byte order, e.g. inet_addr). */
void captive_dns_start(uint32_t answer_ipv4_be);

#ifdef __cplusplus
}
#endif
