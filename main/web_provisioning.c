/*
 * ESP32-C5 Thread + MQTT — Phase 7: Wi-Fi SoftAP web provisioning.
 *
 * Runs only in provisioning mode (Thread/OpenThread is NOT started here, so the
 * radio is free for Wi-Fi). After save it reboots into normal Thread mode.
 */

#include "web_provisioning.h"

#include <stdlib.h>
#include <string.h>

#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/inet.h"

#include "captive_dns.h"
#include "config_store.h"

#define AP_SSID_PREFIX "ESP32C5-Setup-"
#define AP_CHANNEL     6
#define AP_MAX_CONN    4

static const char *TAG = "web_prov";
static httpd_handle_t s_httpd;
static volatile bool s_save_done;

static const char INDEX_HTML_TEMPLATE[] =
    "<!DOCTYPE html><html lang=\"th\"><head>"
    "<meta charset=\"UTF-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
    "<title>ESP32-C5 Setup</title><style>"
    "*{box-sizing:border-box}body{font-family:-apple-system,Segoe UI,sans-serif;max-width:480px;"
    "margin:24px auto;padding:0 16px;color:#222;background:#f7f8fa}h1{font-size:1.3em;margin-bottom:6px}"
    ".sub{color:#666;font-size:.9em;margin-bottom:20px}.card{background:#fff;padding:20px;border-radius:12px;"
    "box-shadow:0 1px 4px rgba(0,0,0,.05)}label{display:block;margin-top:14px;font-size:.85em;color:#555;"
    "font-weight:500}input{width:100%%;padding:10px;margin-top:4px;font-size:16px;border:1px solid #d0d4dc;"
    "border-radius:6px}input:focus{outline:none;border-color:#007aff}button{width:100%%;padding:14px;"
    "margin-top:24px;background:#007aff;color:#fff;border:0;border-radius:8px;font-size:16px;font-weight:600}"
    ".note{color:#888;font-size:.8em;margin-top:6px}</style></head><body>"
    "<h1>ESP32-C5 Setup</h1>"
    "<div class=\"sub\">กรอกค่า แล้วกด Save — device จะ reboot เข้าโหมดปกติ</div>"
    "<div class=\"card\"><form method=\"POST\" action=\"/save\">"
    "<label>MQTT Broker URI</label><input name=\"uri\" value=\"%s\" required>"
    "<label>Port</label><input name=\"port\" type=\"number\" value=\"%u\" min=\"1\" max=\"65535\" required>"
    "<label>Username</label><input name=\"user\" value=\"%s\">"
    "<label>Password</label><input name=\"pass\" type=\"password\" value=\"%s\">"
    "<label>Thread Joiner PSKd</label><input name=\"pskd\" value=\"%s\" required>"
    "<label>Topic Publish (base)</label><input name=\"pub\" value=\"%s\" required>"
    "<label>Topic Subscribe (base)</label><input name=\"sub\" value=\"%s\" required>"
    "<label>Publish Interval (วินาที)</label><input name=\"interval\" type=\"number\" value=\"%u\" min=\"1\" required>"
    "<button type=\"submit\">Save &amp; Reboot</button>"
    "<div class=\"note\">หลังบันทึก device จะปิด Wi-Fi นี้ แล้วต่อ Thread + MQTT อัตโนมัติ</div>"
    "</form></div></body></html>";

static const char DONE_HTML[] =
    "<!DOCTYPE html><html lang=\"th\"><head><meta charset=\"UTF-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>Saved</title>"
    "<style>body{font-family:-apple-system,sans-serif;text-align:center;padding:48px 16px}"
    "h1{color:#28a745}</style></head><body><h1>&#10003; Saved</h1>"
    "<p>Device จะ reboot ใน 3 วินาที</p></body></html>";

static void url_decode(char *s)
{
    char *d = s;
    while (*s) {
        if (*s == '+') {
            *d++ = ' ';
            s++;
        } else if (*s == '%' && s[1] && s[2]) {
            char h[3] = {s[1], s[2], 0};
            *d++ = (char)strtol(h, NULL, 16);
            s += 3;
        } else {
            *d++ = *s++;
        }
    }
    *d = 0;
}

static bool form_field(const char *body, const char *key, char *out, size_t outsz)
{
    size_t klen = strlen(key);
    const char *p = body;
    while (p && *p) {
        const char *amp = strchr(p, '&');
        size_t seg = amp ? (size_t)(amp - p) : strlen(p);
        if (seg > klen && strncmp(p, key, klen) == 0 && p[klen] == '=') {
            size_t vlen = seg - klen - 1;
            if (vlen >= outsz) {
                vlen = outsz - 1;
            }
            memcpy(out, p + klen + 1, vlen);
            out[vlen] = 0;
            url_decode(out);
            return true;
        }
        if (!amp) {
            break;
        }
        p = amp + 1;
    }
    return false;
}

static esp_err_t handler_root(httpd_req_t *req)
{
    app_config_t cur;
    config_load(&cur);
    char *html = malloc(4096);
    if (!html) {
        return ESP_ERR_NO_MEM;
    }
    int n = snprintf(html, 4096, INDEX_HTML_TEMPLATE,
                     cur.mqtt_uri, (unsigned)cur.mqtt_port, cur.mqtt_username, cur.mqtt_password,
                     cur.ot_pskd, cur.mqtt_topic_pub, cur.mqtt_topic_sub,
                     (unsigned)cur.publish_interval_s);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_send(req, html, n);
    free(html);
    return ESP_OK;
}

static esp_err_t handler_save(httpd_req_t *req)
{
    if (req->content_len <= 0 || req->content_len > 2048) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad length");
        return ESP_FAIL;
    }
    char body[2049];
    int total = 0, remaining = req->content_len;
    while (remaining > 0) {
        int r = httpd_req_recv(req, body + total, remaining);
        if (r <= 0) {
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Read fail");
            return ESP_FAIL;
        }
        total += r;
        remaining -= r;
    }
    body[total] = 0;

    app_config_t cfg;
    config_default(&cfg);
    char tmp[16];
    form_field(body, "uri", cfg.mqtt_uri, sizeof(cfg.mqtt_uri));
    if (form_field(body, "port", tmp, sizeof(tmp))) {
        cfg.mqtt_port = (uint16_t)atoi(tmp);
    }
    form_field(body, "user", cfg.mqtt_username, sizeof(cfg.mqtt_username));
    form_field(body, "pass", cfg.mqtt_password, sizeof(cfg.mqtt_password));
    form_field(body, "pskd", cfg.ot_pskd, sizeof(cfg.ot_pskd));
    form_field(body, "pub", cfg.mqtt_topic_pub, sizeof(cfg.mqtt_topic_pub));
    form_field(body, "sub", cfg.mqtt_topic_sub, sizeof(cfg.mqtt_topic_sub));
    if (form_field(body, "interval", tmp, sizeof(tmp))) {
        cfg.publish_interval_s = (uint16_t)atoi(tmp);
    }
    if (cfg.publish_interval_s == 0) {
        cfg.publish_interval_s = 5;
    }

    if (config_save(&cfg) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "NVS save failed");
        return ESP_FAIL;
    }
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_send(req, DONE_HTML, HTTPD_RESP_USE_STRLEN);
    s_save_done = true;
    return ESP_OK;
}

/* Captive portal: redirect any unknown URL to the setup page. */
static esp_err_t handler_catchall(httpd_req_t *req, httpd_err_code_t err)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

static void start_http_server(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    cfg.max_uri_handlers = 4;
    cfg.lru_purge_enable = true;
    if (httpd_start(&s_httpd, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed");
        return;
    }
    httpd_uri_t root = {.uri = "/", .method = HTTP_GET, .handler = handler_root};
    httpd_uri_t save = {.uri = "/save", .method = HTTP_POST, .handler = handler_save};
    httpd_register_uri_handler(s_httpd, &root);
    httpd_register_uri_handler(s_httpd, &save);
    httpd_register_err_handler(s_httpd, HTTPD_404_NOT_FOUND, handler_catchall);
    ESP_LOGI(TAG, "HTTP server on http://192.168.4.1/");
}

static void start_softap(void)
{
    esp_netif_create_default_wifi_ap();
    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init_cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));

    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    wifi_config_t ap = {0};
    int len = snprintf((char *)ap.ap.ssid, sizeof(ap.ap.ssid), "%s%02X%02X%02X",
                       AP_SSID_PREFIX, mac[3], mac[4], mac[5]);
    ap.ap.ssid_len = (uint8_t)len;
    ap.ap.channel = AP_CHANNEL;
    ap.ap.max_connection = AP_MAX_CONN;
    ap.ap.authmode = WIFI_AUTH_OPEN;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_LOGW(TAG, "SoftAP '%s' (open, ch %d, http://192.168.4.1)", ap.ap.ssid, AP_CHANNEL);
}

esp_err_t web_provisioning_run(void)
{
    ESP_LOGW(TAG, "=== PROVISIONING MODE ===");
    start_softap();
    start_http_server();
    captive_dns_start(inet_addr("192.168.4.1"));

    while (!s_save_done) {
        vTaskDelay(pdMS_TO_TICKS(500));
    }
    vTaskDelay(pdMS_TO_TICKS(3000)); /* flush HTTP response */
    ESP_LOGW(TAG, "saved — rebooting");
    esp_restart();
    return ESP_OK;
}
