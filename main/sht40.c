/*
 * ESP32-C5 Thread + MQTT — Phase 4: SHT40 temperature/humidity sensor.
 */

#include "sht40.h"

#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define SDA_IO         GPIO_NUM_6
#define SCL_IO         GPIO_NUM_7
#define SHT40_ADDR     0x44
#define SHT40_CMD_MEAS 0xFD /* high-precision measurement, no clock stretching */
#define SHT40_CMD_RST  0x94 /* soft reset */

static const char *TAG = "sht40";

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
static bool s_present;

esp_err_t sht40_init(void)
{
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = -1,
        .sda_io_num = SDA_IO,
        .scl_io_num = SCL_IO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t err = i2c_new_master_bus(&bus_cfg, &s_bus);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c_new_master_bus failed: 0x%x", err);
        return err;
    }

    err = i2c_master_probe(s_bus, SHT40_ADDR, 50);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "SHT40 not found at 0x%02x (err 0x%x)", SHT40_ADDR, err);
        return err;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = SHT40_ADDR,
        .scl_speed_hz = 100000,
    };
    err = i2c_master_bus_add_device(s_bus, &dev_cfg, &s_dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c_master_bus_add_device failed: 0x%x", err);
        return err;
    }

    /* Soft reset, then let the sensor settle (~1 ms needed; wait 5 ms). */
    uint8_t reset = SHT40_CMD_RST;
    err = i2c_master_transmit(s_dev, &reset, 1, 100);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "soft reset failed: 0x%x (continuing)", err);
    }
    vTaskDelay(pdMS_TO_TICKS(5));

    s_present = true;
    ESP_LOGI(TAG, "SHT40 ready at 0x%02x (SDA=GPIO%d SCL=GPIO%d)", SHT40_ADDR, SDA_IO, SCL_IO);
    return ESP_OK;
}

bool sht40_present(void)
{
    return s_present;
}

static esp_err_t sht40_measure_once(float *temp_c, float *rh_pct)
{
    uint8_t cmd = SHT40_CMD_MEAS;
    esp_err_t err = i2c_master_transmit(s_dev, &cmd, 1, 100);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "measure cmd tx failed: 0x%x", err);
        return err;
    }

    /* Iron rule #10: FreeRTOS tick = 10 ms (HZ=100), so pdMS_TO_TICKS(15) rounds
     * to a single tick (0-10 ms) — too short for the ~8.2 ms typ / 10 ms max
     * conversion and the sensor NACKs (0x108) intermittently. vTaskDelay(2) =
     * 2 ticks = 20 ms always clears the conversion window. */
    vTaskDelay(2);

    uint8_t buf[6] = {0};
    err = i2c_master_receive(s_dev, buf, sizeof(buf), 100);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "read rx failed: 0x%x", err);
        return err;
    }

    uint16_t t_raw = ((uint16_t)buf[0] << 8) | buf[1];
    uint16_t rh_raw = ((uint16_t)buf[3] << 8) | buf[4];

    if (temp_c) {
        *temp_c = -45.0f + 175.0f * ((float)t_raw / 65535.0f);
    }
    if (rh_pct) {
        float rh = -6.0f + 125.0f * ((float)rh_raw / 65535.0f);
        if (rh > 100.0f) {
            rh = 100.0f;
        } else if (rh < 0.0f) {
            rh = 0.0f;
        }
        *rh_pct = rh;
    }
    return ESP_OK;
}

esp_err_t sht40_read(float *temp_c, float *rh_pct)
{
    if (!s_present || s_dev == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    /* Retry a couple times: a single I2C NACK/timeout (err 0x107/0x108) is
     * usually transient — better one extra read than a null telemetry sample. */
    const int max_attempts = 3;
    esp_err_t err = ESP_FAIL;
    for (int attempt = 1; attempt <= max_attempts; attempt++) {
        err = sht40_measure_once(temp_c, rh_pct);
        if (err == ESP_OK) {
            if (attempt > 1) {
                ESP_LOGW(TAG, "read OK on attempt %d", attempt);
            }
            return ESP_OK;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    ESP_LOGW(TAG, "read failed after %d attempts: 0x%x", max_attempts, err);
    return err;
}
