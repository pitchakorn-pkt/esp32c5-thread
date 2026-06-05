/*
 * ESP32-C5 Thread + MQTT — Phase 7: provisioned config in NVS.
 */

#include "config_store.h"

#include <string.h>

#include "esp_log.h"
#include "nvs.h"

/* Project-unique namespace — must NOT collide with the old esp32c5_ot_cli
 * project's "appcfg" namespace that may still be in this chip's NVS. */
#define NS_NAME    "c5thread"
#define KEY_BLOB   "cfg_v1"
#define KEY_PROVED "proved"
#define KEY_REJOIN "rejoin"

static const char *TAG = "config_store";

void config_default(app_config_t *out)
{
    memset(out, 0, sizeof(*out));
    strncpy(out->mqtt_uri, "mqtt://5.223.80.173", sizeof(out->mqtt_uri) - 1);
    out->mqtt_port = 1884;
    strncpy(out->mqtt_username, "test", sizeof(out->mqtt_username) - 1);
    strncpy(out->mqtt_password, "test", sizeof(out->mqtt_password) - 1);
    strncpy(out->mqtt_topic_pub, "esp32c5/data/aa", sizeof(out->mqtt_topic_pub) - 1);
    strncpy(out->mqtt_topic_sub, "esp32c5/cmd", sizeof(out->mqtt_topic_sub) - 1);
    strncpy(out->ot_pskd, "THREAD12", sizeof(out->ot_pskd) - 1);
    out->publish_interval_s = 5;
}

esp_err_t config_load(app_config_t *out)
{
    config_default(out);
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS_NAME, NVS_READONLY, &h);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "no NVS namespace, using defaults");
        return err;
    }
    size_t sz = sizeof(*out);
    err = nvs_get_blob(h, KEY_BLOB, out, &sz);
    nvs_close(h);
    if (err != ESP_OK || sz != sizeof(*out)) {
        ESP_LOGW(TAG, "no stored config (err=0x%x sz=%u), using defaults", err, (unsigned)sz);
        config_default(out);
        return ESP_ERR_NOT_FOUND;
    }
    ESP_LOGI(TAG, "config loaded: uri=%s port=%u pub=%s pskd=%s",
             out->mqtt_uri, out->mqtt_port, out->mqtt_topic_pub, out->ot_pskd);
    return ESP_OK;
}

esp_err_t config_save(const app_config_t *cfg)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS_NAME, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "nvs_open failed: 0x%x", err);
        return err;
    }
    err = nvs_set_blob(h, KEY_BLOB, cfg, sizeof(*cfg));
    if (err == ESP_OK) {
        err = nvs_set_u8(h, KEY_PROVED, 1);
    }
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    ESP_LOGI(TAG, "config save %s", err == ESP_OK ? "OK" : "FAILED");
    return err;
}

bool config_is_provisioned(void)
{
    nvs_handle_t h;
    if (nvs_open(NS_NAME, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    uint8_t flag = 0;
    esp_err_t err = nvs_get_u8(h, KEY_PROVED, &flag);
    nvs_close(h);
    return (err == ESP_OK) && (flag == 1);
}

esp_err_t config_reset(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS_NAME, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    nvs_erase_all(h);
    nvs_commit(h);
    nvs_close(h);
    ESP_LOGW(TAG, "config erased");
    return ESP_OK;
}

esp_err_t config_request_rejoin(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS_NAME, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_u8(h, KEY_REJOIN, 1);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

bool config_take_rejoin(void)
{
    nvs_handle_t h;
    if (nvs_open(NS_NAME, NVS_READWRITE, &h) != ESP_OK) {
        return false;
    }
    uint8_t flag = 0;
    bool set = (nvs_get_u8(h, KEY_REJOIN, &flag) == ESP_OK) && (flag == 1);
    if (set) {
        nvs_erase_key(h, KEY_REJOIN);
        nvs_commit(h);
    }
    nvs_close(h);
    return set;
}
