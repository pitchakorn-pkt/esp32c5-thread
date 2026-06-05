/*
 * ESP32-C5 Thread + MQTT — Phase 5: MQTT over Thread/NAT64.
 */

#include "mqtt_app.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "driver/temperature_sensor.h"

#include "mqtt_client.h"
#include "esp_transport_ssl.h"

#include "esp_openthread.h"
#include "esp_openthread_lock.h"
#include "esp_openthread_dns64.h"
#include "lwip/ip6_addr.h"
#include "openthread/dataset.h"
#include "openthread/instance.h"
#include "openthread/ip6.h"
#include "openthread/link.h"
#include "openthread/thread.h"

#include "config_store.h"
#include "ext_led.h"
#include "status_led.h"

#define ATTACH_POLL_US (3LL * 1000 * 1000)

/*
 * NAT64 over Thread, the RIGHT way (iron rule #5):
 *
 * The esp_openthread DNS64 lwip hook (lwip_hook_dns_external_resolve) intercepts
 * every resolve whose addrtype != IPv4 while the OT netif is default. It does an
 * IPv4 DNS lookup of the given string and, if the result is IPv4, rewrites it to
 * NAT64 IPv6 (prefix + the IPv4). It is built for a HOSTNAME or an IPv4 literal.
 *
 * The old project synthesized the IPv6 itself and passed an IPv6 *literal* — the
 * hook then tried to IPv4-DNS-resolve "fd..:..::..", which fails (getaddrinfo
 * EAI_FAIL 202 / esp_tls 0x8001). That is why NAT64 never worked end-to-end.
 *
 * Fix: pass the bare IPv4 literal and let the hook synthesize NAT64. We must NOT
 * force AF_INET (that disables the hook); AF_UNSPEC (IPv4_IPv6) lets it run.
 */
#define MQTT_FORCE_AF_INET6 0

static const char *TAG = "mqtt_app";

static esp_mqtt_client_handle_t s_client;
static esp_timer_handle_t s_attach_timer;
static temperature_sensor_handle_t s_cpu_temp;
static bool s_started;
static bool s_connected;
static app_config_t s_cfg;
static char s_eui64[17];
static char s_client_id[24];     /* "esp32c5-" + first 6 EUI64 bytes */
static char s_topic_pub[96];     /* "<cfg.pub>/<eui64>" */
static char s_topic_cmd[64];     /* "<cfg.sub>" — prefix that marks a command */
static char s_topic_sub_wild[66]; /* "<cfg.sub>/#" — subscription */

/* Latest SHT40 sample, cached so CMD handlers can re-publish without touching I2C
 * (the sensor task is the sole reader). */
static float s_last_t, s_last_rh;
static bool s_last_valid;

static otDeviceRole role_locked(void)
{
    esp_openthread_lock_acquire(portMAX_DELAY);
    otDeviceRole r = otThreadGetDeviceRole(esp_openthread_get_instance());
    esp_openthread_lock_release();
    return r;
}

static void format_ip6(const otIp6Address *a, char *out, size_t sz)
{
    snprintf(out, sz, "%x:%x:%x:%x:%x:%x:%x:%x",
             (a->mFields.m8[0] << 8) | a->mFields.m8[1],
             (a->mFields.m8[2] << 8) | a->mFields.m8[3],
             (a->mFields.m8[4] << 8) | a->mFields.m8[5],
             (a->mFields.m8[6] << 8) | a->mFields.m8[7],
             (a->mFields.m8[8] << 8) | a->mFields.m8[9],
             (a->mFields.m8[10] << 8) | a->mFields.m8[11],
             (a->mFields.m8[12] << 8) | a->mFields.m8[13],
             (a->mFields.m8[14] << 8) | a->mFields.m8[15]);
}

static void publish_telemetry(void)
{
    if (!s_connected) {
        return;
    }

    esp_openthread_lock_acquire(portMAX_DELAY);
    otInstance *inst = esp_openthread_get_instance();
    otDeviceRole role = otThreadGetDeviceRole(inst);
    uint16_t rloc = otThreadGetRloc16(inst);
    uint32_t partition = otThreadGetPartitionId(inst);
    uint16_t panid = otLinkGetPanId(inst);
    uint8_t channel = otLinkGetChannel(inst);

    char ext_addr[17] = "";
    const otExtAddress *ea = otLinkGetExtendedAddress(inst);
    if (ea) {
        for (int i = 0; i < OT_EXT_ADDRESS_SIZE; i++) {
            snprintf(ext_addr + i * 2, 3, "%02x", ea->m8[i]);
        }
    }
    char ext_panid[17] = "";
    const otExtendedPanId *xp = otThreadGetExtendedPanId(inst);
    if (xp) {
        for (int i = 0; i < OT_EXT_PAN_ID_SIZE; i++) {
            snprintf(ext_panid + i * 2, 3, "%02x", xp->m8[i]);
        }
    }

    int8_t parent_rssi = 0;
    bool have_rssi = (otThreadGetParentAverageRssi(inst, &parent_rssi) == OT_ERROR_NONE);

    char net_name[32] = "";
    otOperationalDataset ds;
    if (otDatasetGetActive(inst, &ds) == OT_ERROR_NONE && ds.mComponents.mIsNetworkNamePresent) {
        memcpy(net_name, ds.mNetworkName.m8, sizeof(ds.mNetworkName.m8));
        net_name[sizeof(ds.mNetworkName.m8) - 1] = 0;
    }

    char ip_json[320] = "[";
    size_t ip_off = 1;
    for (const otNetifAddress *addr = otIp6GetUnicastAddresses(inst);
         addr != NULL && ip_off < sizeof(ip_json) - 48; addr = addr->mNext) {
        char one[48];
        format_ip6(&addr->mAddress, one, sizeof(one));
        int w = snprintf(ip_json + ip_off, sizeof(ip_json) - ip_off,
                         "%s\"%s\"", (ip_off > 1 ? "," : ""), one);
        if (w > 0) {
            ip_off += w;
        }
    }
    ip_json[ip_off++] = ']';
    ip_json[ip_off] = 0;
    esp_openthread_lock_release();

    char sensor[64] = "\"temp_c\":null,\"rh_pct\":null";
    if (s_last_valid) {
        snprintf(sensor, sizeof(sensor), "\"temp_c\":%.2f,\"rh_pct\":%.2f", s_last_t, s_last_rh);
    }

    char cpu[16] = "null";
    if (s_cpu_temp) {
        float c = 0;
        if (temperature_sensor_get_celsius(s_cpu_temp, &c) == ESP_OK) {
            snprintf(cpu, sizeof(cpu), "%.1f", c);
        }
    }

    char rssi[8] = "null";
    if (have_rssi) {
        snprintf(rssi, sizeof(rssi), "%d", parent_rssi);
    }

    int64_t uptime = esp_timer_get_time() / 1000000;
    char payload[768];
    int n = snprintf(payload, sizeof(payload),
                     "{\"id\":\"%s\",\"eui64\":\"%s\",\"ext_addr\":\"%s\","
                     "\"role\":\"%s\",\"rloc\":\"0x%04x\",\"partition\":\"0x%08lx\","
                     "\"net\":\"%s\",\"panid\":\"0x%04x\",\"channel\":%u,\"ext_panid\":\"%s\","
                     "\"ip\":%s,%s,\"cpu_temp\":%s,\"rssi\":%s,"
                     "\"heap_free\":%lu,\"heap_min\":%lu,\"uptime\":%lld}",
                     s_client_id, s_eui64, ext_addr,
                     otThreadDeviceRoleToString(role), rloc, (unsigned long)partition,
                     net_name, panid, channel, ext_panid,
                     ip_json, sensor, cpu, rssi,
                     (unsigned long)esp_get_free_heap_size(),
                     (unsigned long)esp_get_minimum_free_heap_size(),
                     (long long)uptime);

    int id = esp_mqtt_client_publish(s_client, s_topic_pub, payload, n, 1, 0);
    ESP_LOGI(TAG, "pub id=%d %s -> %s", id, s_topic_pub, payload);
}

void mqtt_app_publish_reading(float temp_c, float rh_pct, bool valid)
{
    s_last_t = temp_c;
    s_last_rh = rh_pct;
    s_last_valid = valid;
    publish_telemetry();
}

/* Handle a CMD JSON from MQTT_TOPIC_SUB. Tolerant substring match (no JSON parser). */
static void handle_command(const char *data, int len)
{
    if (len <= 0) {
        return;
    }
    if (memmem(data, len, "\"led\"", 5)) {
        /* External LED on GPIO25: {"cmd":"led","on":true|false} */
        if (memmem(data, len, "false", 5)) {
            ext_led_set(false);
            ESP_LOGI(TAG, "cmd: led -> off");
        } else if (memmem(data, len, "true", 4)) {
            ext_led_set(true);
            ESP_LOGI(TAG, "cmd: led -> on");
        } else {
            ESP_LOGW(TAG, "cmd: led needs on:true/false");
        }
        return;
    }
    if (memmem(data, len, "\"rejoin\"", 8)) {
        ESP_LOGW(TAG, "cmd: rejoin -> clear Thread dataset + reboot");
        config_request_rejoin();
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_restart();
    } else if (memmem(data, len, "\"reset\"", 7)) {
        ESP_LOGW(TAG, "cmd: reset -> factory reset (wipe NVS) + reboot");
        nvs_flash_erase();
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_restart();
    } else if (memmem(data, len, "\"reboot\"", 8)) {
        ESP_LOGW(TAG, "cmd: reboot");
        vTaskDelay(pdMS_TO_TICKS(500));
        esp_restart();
    } else if (memmem(data, len, "\"device\"", 8) || memmem(data, len, "\"status\"", 8) ||
               memmem(data, len, "\"read\"", 6)) {
        ESP_LOGI(TAG, "cmd: publish telemetry on request");
        publish_telemetry();
    } else {
        ESP_LOGW(TAG, "cmd: unrecognized payload (%.*s)", len, data);
    }
}

static void mqtt_event_handler(void *args, esp_event_base_t base,
                               int32_t event_id, void *event_data)
{
    esp_mqtt_event_handle_t event = event_data;
    switch ((esp_mqtt_event_id_t)event_id) {
#if MQTT_FORCE_AF_INET6
    case MQTT_EVENT_BEFORE_CONNECT: {
        esp_transport_handle_t t = esp_mqtt_client_get_transport(s_client, "mqtt");
        if (t) {
            esp_transport_ssl_set_addr_family(t, ESP_TLS_AF_INET6);
            ESP_LOGW(TAG, "forced socket AF_INET6 (NAT64 path)");
        }
        break;
    }
#endif
    case MQTT_EVENT_CONNECTED:
        ESP_LOGI(TAG, "CONNECTED to broker");
        s_connected = true;
        status_led_set_color(0, 30, 0); /* green: MQTT up */
        esp_mqtt_client_subscribe(s_client, s_topic_sub_wild, 1);
        break;
    case MQTT_EVENT_DISCONNECTED:
        ESP_LOGW(TAG, "DISCONNECTED");
        s_connected = false;
        break;
    case MQTT_EVENT_SUBSCRIBED:
        ESP_LOGI(TAG, "SUBSCRIBED to %s", s_topic_sub_wild);
        break;
    case MQTT_EVENT_DATA:
        ESP_LOGI(TAG, "RX [%.*s] %.*s", event->topic_len, event->topic,
                 event->data_len, event->data);
        /* Wildcard sub: any topic under esp32c5/cmd[/...] is a command. The
         * subtopic (e.g. esp32c5/cmd/led) is available in event->topic for
         * future per-subtopic routing (LED on/off, etc.). */
        if (event->topic_len >= (int)strlen(s_topic_cmd) &&
            memcmp(event->topic, s_topic_cmd, strlen(s_topic_cmd)) == 0) {
            handle_command(event->data, event->data_len);
        }
        break;
    case MQTT_EVENT_ERROR:
        ESP_LOGE(TAG, "ERROR type=%d sock_errno=%d esp_tls_err=0x%x",
                 event->error_handle ? event->error_handle->error_type : -1,
                 event->error_handle ? event->error_handle->esp_transport_sock_errno : -1,
                 event->error_handle ? event->error_handle->esp_tls_last_esp_err : 0);
        break;
    default:
        break;
    }
}

static esp_err_t start_client(void)
{
    /* Pass the bare IPv4 literal: the esp_openthread DNS64 lwip hook turns it into
     * a NAT64 IPv6 address during resolution. Gate on the NAT64 prefix being
     * advertised, otherwise the hook can't synthesize and the connect would fail. */
    ip6_addr_t prefix;
    if (esp_openthread_get_nat64_prefix(&prefix) != ESP_OK) {
        ESP_LOGW(TAG, "NAT64 prefix not advertised yet — deferring MQTT connect");
        return ESP_ERR_INVALID_STATE;
    }
    ESP_LOGI(TAG, "NAT64 prefix available; connecting to broker %s:%d (via NAT64)",
             s_cfg.mqtt_uri, s_cfg.mqtt_port);

    esp_mqtt_client_config_t cfg = {
        .broker = {
            .address = {
                .uri = s_cfg.mqtt_uri,
                .port = s_cfg.mqtt_port,
            },
        },
        .credentials = {
            .username = s_cfg.mqtt_username,
            .client_id = s_client_id,
            .authentication = {.password = s_cfg.mqtt_password},
        },
        .session = {.keepalive = 30},
        .network = {.reconnect_timeout_ms = 5000, .timeout_ms = 10000},
    };
    s_client = esp_mqtt_client_init(&cfg);
    if (!s_client) {
        ESP_LOGE(TAG, "esp_mqtt_client_init failed");
        return ESP_FAIL;
    }
    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    esp_err_t err = esp_mqtt_client_start(s_client);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_mqtt_client_start failed: 0x%x", err);
        return err;
    }
    ESP_LOGI(TAG, "MQTT client started (id=%s, topic=%s)", s_eui64, s_topic_pub);
    return ESP_OK;
}

static void attach_poll_cb(void *arg)
{
    if (s_started) {
        return;
    }
    otDeviceRole role = role_locked();
    if (role != OT_DEVICE_ROLE_CHILD && role != OT_DEVICE_ROLE_ROUTER &&
        role != OT_DEVICE_ROLE_LEADER) {
        return; /* not attached yet */
    }
    if (start_client() == ESP_OK) {
        s_started = true;
        esp_timer_stop(s_attach_timer);
    }
}

void mqtt_app_start(const app_config_t *cfg)
{
    s_cfg = *cfg;

    uint8_t mac[8] = {0};
    if (esp_read_mac(mac, ESP_MAC_IEEE802154) != ESP_OK) {
        esp_read_mac(mac, ESP_MAC_EFUSE_FACTORY);
    }
    for (int i = 0; i < 8; i++) {
        snprintf(s_eui64 + i * 2, 3, "%02x", mac[i]);
    }
    snprintf(s_client_id, sizeof(s_client_id), "esp32c5-%02x%02x%02x%02x%02x%02x",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    snprintf(s_topic_pub, sizeof(s_topic_pub), "%s/%s", s_cfg.mqtt_topic_pub, s_eui64);
    snprintf(s_topic_cmd, sizeof(s_topic_cmd), "%s", s_cfg.mqtt_topic_sub);
    snprintf(s_topic_sub_wild, sizeof(s_topic_sub_wild), "%s/#", s_cfg.mqtt_topic_sub);

    temperature_sensor_config_t tcfg = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
    if (temperature_sensor_install(&tcfg, &s_cpu_temp) != ESP_OK ||
        temperature_sensor_enable(s_cpu_temp) != ESP_OK) {
        ESP_LOGW(TAG, "CPU temperature sensor unavailable");
        s_cpu_temp = NULL;
    }

    esp_timer_create_args_t a = {.callback = attach_poll_cb, .name = "mqtt_attach"};
    ESP_ERROR_CHECK(esp_timer_create(&a, &s_attach_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(s_attach_timer, ATTACH_POLL_US));
    ESP_LOGI(TAG, "MQTT app started, waiting for Thread attach (topic=%s)", s_topic_pub);
}

bool mqtt_app_connected(void)
{
    return s_connected;
}
