/*
 * ESP32-C5 Thread + MQTT — Phase 7: captive-portal DNS server.
 */

#include "captive_dns.h"

#include <string.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define DNS_PORT 53
#define DNS_MAX_LEN 512

static const char *TAG = "captive_dns";
static uint32_t s_answer_ipv4_be;

static void dns_task(void *arg)
{
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(TAG, "socket failed");
        vTaskDelete(NULL);
        return;
    }
    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_addr.s_addr = htonl(INADDR_ANY),
        .sin_port = htons(DNS_PORT),
    };
    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        ESP_LOGE(TAG, "bind :53 failed");
        close(sock);
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "captive DNS on :53 -> 192.168.4.1");

    uint8_t buf[DNS_MAX_LEN];
    while (1) {
        struct sockaddr_in src;
        socklen_t slen = sizeof(src);
        int n = recvfrom(sock, buf, sizeof(buf), 0, (struct sockaddr *)&src, &slen);
        if (n < 12) {
            continue; /* need at least a DNS header */
        }

        /* Turn the query into an answer: QR=1, AA, RA, ANCOUNT=1. */
        buf[2] = 0x81;
        buf[3] = 0x80;
        buf[6] = 0; buf[7] = 1;   /* ANCOUNT = 1 */
        buf[8] = 0; buf[9] = 0;   /* NSCOUNT  */
        buf[10] = 0; buf[11] = 0; /* ARCOUNT  */

        /* Skip the question (QNAME labels .. 0, then QTYPE+QCLASS). */
        int p = 12;
        while (p < n && buf[p] != 0) {
            p += buf[p] + 1;
            if (p >= n) {
                break;
            }
        }
        p += 1; /* null label */
        p += 4; /* QTYPE + QCLASS */
        if (p + 16 > (int)sizeof(buf)) {
            continue;
        }

        /* Answer: name ptr 0xC00C, TYPE A, CLASS IN, TTL 60, RDLEN 4, RDATA ip. */
        buf[p++] = 0xC0; buf[p++] = 0x0C;
        buf[p++] = 0x00; buf[p++] = 0x01;
        buf[p++] = 0x00; buf[p++] = 0x01;
        buf[p++] = 0x00; buf[p++] = 0x00;
        buf[p++] = 0x00; buf[p++] = 0x3C;
        buf[p++] = 0x00; buf[p++] = 0x04;
        memcpy(&buf[p], &s_answer_ipv4_be, 4);
        p += 4;

        sendto(sock, buf, p, 0, (struct sockaddr *)&src, slen);
    }
}

void captive_dns_start(uint32_t answer_ipv4_be)
{
    s_answer_ipv4_be = answer_ipv4_be;
    xTaskCreate(dns_task, "captive_dns", 4096, NULL, 4, NULL);
}
