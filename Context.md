# OT Sensor Node RS485 — Project Context

## Overview

ESP32-C6 firmware สำหรับ IoT sensor node ที่ใช้ **OpenThread** เป็น network transport และส่งข้อมูลผ่าน **MQTT** ไปยัง broker ภายนอก อ่านข้อมูลจาก RS485 sensor (Modbus RTU) และส่งผ่าน Thread mesh → Border Router (NAT64) → Internet → MQTT broker

---

## Hardware

| GPIO | Function | หมายเหตุ |
|------|----------|---------|
| GPIO8 | WS2812 RGB LED | LED status indicator |
| GPIO9 | BOOT button | Active-low, factory reset |
| GPIO10 | Sensor power switch | MOSFET, controls RS485 sensor VCC |
| GPIO18 | RS485 UART TX | UART1 |
| GPIO19 | RS485 UART RX | UART1 |
| GPIO3 | Battery ADC | ADC1_CH3, 10kΩ/10kΩ voltage divider |

**RS485 Sensor:** NPK soil sensor, Modbus RTU, addr=0x01, 9600 baud, 6 registers (temp, ph, ec, n, p, k)

**Battery:** LiPo 3.0V–4.2V, voltage divider ratio 2.0 (R1=R2=10kΩ), ADC calibration: curve fitting

---

## ESP-IDF & Build

- **ESP-IDF version:** v5.5.2
- **Target chip:** ESP32-C6
- **Flash:** `idf.py -p COM13 flash`
- **Monitor:** `idf.py -p COM13 monitor`
- **COM port:** COM13 (CH343 USB-Serial)
- **Partition:** custom `partitions.csv` — NVS 24KB, app 1.9MB

---

## Architecture — FreeRTOS Tasks

```
app_main()
├── led_task          (priority 4)  — LED state machine via queue
├── ot_task           (priority 5)  — OpenThread mainloop
│   ├── button_task   (priority 5)  — BOOT button polling
│   └── sensor_publish_task (priority 3) — auto-publish RS485 data
└── [web_config_start — first boot only, blocks → reboots]
```

---

## Boot Flow

```
Power ON
  ↓
NVS initialized
  ↓
config_mgr_is_configured()?
  ├─ NO  → WiFi AP + web config portal (never returns, reboots after save)
  └─ YES → load config from NVS
              ↓
           start ot_task → Thread join → MQTT start (2s delay)
```

**Factory Reset:** กด BOOT 3 วิ → erase NVS → reboot → web config

---

## Device Identity (EUI-64)

```c
// ดึงจาก IEEE 802.15.4 MAC address (8 bytes, lowercase hex)
get_device_id() → "404ccafffe57ee64"   // 16 chars lowercase
```

ใช้เป็น: MQTT client_id, topic suffix, WiFi AP name suffix

---

## MQTT Topics

| | Topic | รูปแบบ |
|---|---|---|
| **Publish data** | `Theard/{eui64}/Rps` | auto-generated จาก EUI64 |
| **Subscribe CMD** | `Theard/{eui64}/cmd` | auto-generated จาก EUI64 |

ตัวอย่าง:
```
Pub: Theard/404ccafffe57ee64/Rps
Sub: Theard/404ccafffe57ee64/cmd
```

MQTT keepalive: 15s, TCP keepalive: idle=10s, interval=5s, count=3

---

## Web Config Portal (First Boot)

- **WiFi AP:** `OT-{8 หลักท้าย eui64}` เช่น `OT-FFE57EE64`  *(ตัวพิมพ์ใหญ่)*
- **Password:** `{8 หลักท้าย eui64}` เช่น `FFE57EE64`
- **URL:** `http://192.168.4.1`
- **Login:** admin/admin (default)

**Required fields:**
- Broker IP/Hostname *(ต้องกรอก)*
- Port *(ต้องกรอก)*
- Joiner PSKd *(ต้องกรอก — ใช้ join Thread)*

**Default fields:**
- Publish Topic: `Theard/{eui64}/Rps`
- Time Send: 10 วิ

**Config storage:** NVS namespace `devcfg`

---

## Sensor Read Sequence (GPIO10 Switch)

```
wait publish_interval_ms
  ↓ (MQTT connected)
take sSensorMutex
GPIO10 HIGH → รอ 1000ms (warm-up)
  ↓
Modbus read (guarded by sModbusMutex)
  ↓
publish MQTT
  ↓
รอ 2000ms → GPIO10 LOW
give sSensorMutex
```

`sSensorMutex` ป้องกัน CMD และ auto-publish ชนกัน

---

## MQTT CMD List

**Subscribe:** `Theard/{eui64}/cmd`

### Sensor (GPIO10 ON/OFF อัตโนมัติ)
| CMD | Payload |
|---|---|
| `read` | `{"cmd":"read","sensor":"npk","addr":1}` |
| `read_raw` | `{"cmd":"read_raw","addr":1,"reg":1,"count":6}` |
| `modbus_read` | `{"cmd":"modbus_read","addr":1,"reg":1,"count":6}` |
| `modbus_write` | `{"cmd":"modbus_write","addr":1,"reg":1,"value":100}` |

### Device Info
| CMD | Response |
|---|---|
| `{"cmd":"device"}` | battery_soc, rssi, cpu_temp, thread_role, thread, mqtt |

### System
| CMD | Response |
|---|---|
| `{"cmd":"status"}` | thread, mqtt |
| `{"cmd":"sensors"}` | sensor_types |
| `{"cmd":"reboot"}` | รีบูทหลัง 1s |

---

## JSON Data Format (Auto-publish)

```json
{
  "sensor": "npk",
  "addr": 1,
  "temp": 25.20,
  "ph": 7.40,
  "ec": 30.00,
  "n": 67.00,
  "p": 163.00,
  "k": 156.00,
  "battery_soc": 24.83,
  "rssi": -62.00,
  "cpu_temp": 36.50,
  "eui64": "404ccafffe57ee64"
}
```

ทุกค่าทศนิยม 2 ตำแหน่ง (`cj_num`)

---

## LED Status

| สี / Pattern | สถานะ |
|---|---|
| 🔴 Blink ช้า | First boot — รอ web config |
| 🔵 Blink ช้า | รอ join Thread |
| 🔵 Blink เร็ว | กำลัง join Thread |
| 🔵 Solid | Thread + MQTT ปกติ |
| 🟠 Blink | Thread OK แต่ MQTT/Border Router หลุด |
| 🟢 Solid | กำลังอ่านเซ็นเซอร์ (GPIO10 ON) |
| 🟢 Flash | ส่ง MQTT สำเร็จ |
| 🔴 Blink เร็ว | กด BOOT ค้าง (เตือน factory reset) |
| 🔴 Solid | กำลัง factory reset |

---

## NVS Config Fields

| Key | Field | หมายเหตุ |
|---|---|---|
| `broker` | mqtt_broker | IP/hostname |
| `port` | mqtt_port | ต้องกรอก |
| `user` | mqtt_user | optional |
| `pass` | mqtt_pass | optional |
| `topic` | mqtt_topic | ไม่ได้ใช้ publish (ใช้ sDataTopic แทน) |
| `pskd` | ot_pskd | Thread joiner credential |
| `pub_int` | publish_interval_ms | ms |
| `cfgd` | — | flag: configured = 1 |

---

## Key Defines

```c
MQTT_TOPIC_CMD_BASE   "Theard"
MQTT_KEEPALIVE_SEC    15
RS485_TX_PIN          GPIO18
RS485_RX_PIN          GPIO19
SENSOR_SWITCH_PIN     GPIO10
SENSOR_SWITCH_PRE_MS  1000
SENSOR_SWITCH_POST_MS 2000
BATT_ADC_CHANNEL      ADC_CHANNEL_3  // GPIO3
BATT_VOLT_MIN_MV      3000           // 0% SOC
BATT_VOLT_MAX_MV      4200           // 100% SOC
BATT_VDIV_RATIO       2.0f           // 10kΩ/10kΩ
```

---

## Network Topology

```
ESP32-C6
  [Thread IEEE 802.15.4]
        ↓
  Border Router
  [NAT64 → IPv4]
        ↓
   Internet
        ↓
  MQTT Broker (user-configured)
```

Thread ใช้ Joiner role ด้วย PSKd — กด BOOT button เพื่อ start joiner

---

## Git History

```
c3437cc  Add Thread role to device CMD response
a110c47  Add editor config and backup file
0c40edb  OT Sensor Node - ESP32-C6 working state (initial)
```
