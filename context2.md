# Context 2 — ESP32-C5 Thread + MQTT (handoff for fresh Claude session)

> Snapshot ของสภาพ project ปัจจุบัน + สิ่งที่ stuck + lessons learned
> เพื่อให้ session ถัดไปวิเคราะห์ + rebuild/fix ได้

## 1. Project goal

ESP32-C5 dev board ทำหน้าที่ Thread end device → publish telemetry ไป MQTT broker (IPv4) ผ่าน OTBR + NAT64

```
ESP32-C5 (Thread end device)
  ├─ SHT40 sensor (I2C GPIO6=SDA / GPIO7=SCL) → temp + humidity
  └─ Telemetry: CPU die temp, Wi-Fi RSSI, heap, uptime, EUI64
        ↓ 802.15.4 radio
  OTBR (Linux + RCP)
  ├─ Thread leader + Border Agent + Commissioner
  └─ NAT64 (Thread IPv6 → IPv4 internet)
        ↓
  MQTT broker 116.204.182.77:1883
        ↓
  MQTTX (user subscribe)
```

## 2. Hardware

- **Board:** ESP32-C5 dev kit (third-party หรือ Espressif DevKitC)
- **Pins:** BOOT=GPIO28, RGB LED=GPIO27, UART0=GPIO11/12, I2C SDA=GPIO6 SCL=GPIO7
- **Factory MAC:** `d0:cf:13:e3:6a:2c`
- **EUI64:** `d0cf13feffe36a2c` (insert `fe:ff` ตรงกลาง)
- **Sensor:** SHT40 บน I2C address `0x44`
- **Port:** `/dev/cu.usbserial-3120` (115200)
- **ESP-IDF:** v6.0.1

## 3. โค้ดปัจจุบัน (`main/`)

| ไฟล์ | หน้าที่ |
|---|---|
| `esp_ot_cli.c` | app_main, OT lifecycle, joiner orchestration, button handler |
| `mqtt_app.c` | MQTT client init, publish_status_cb, NAT64 synthesis, AF_INET6 workaround |
| `thread_joiner.c` | otJoinerStart wrapper, clear_credentials |
| `sht40.c` | I2C bus + SHT40 driver (probe, read T/RH) |
| `i2c_scan.c` | Diagnostic I2C scanner (loop scan until contact stable) |
| `config_store.c` | NVS-backed MQTT config (uri, port, topic_pub/sub, approved flag) |
| `web_provisioning.c` | SoftAP + HTTP form (กรอก MQTT config ครั้งแรก) |
| `captive_dns.c` | DNS fake สำหรับ captive portal |
| `button.c` | GPIO28 BOOT button (5-10s = PAIRING, 10+s = RESET) |
| `status_led.c` | RGB LED state per Thread role |

### Constants ปัจจุบันใน `esp_ot_cli.c`

```c
#define JOINER_PSKD "THREAD12"               // PSKd ต้องตรงกับ OTBR commissioner
#define FORCE_CLEAR_THREAD_CREDS 0           // one-shot wipe NVS (set 1 → flash → 0 → flash)
```

### LED mapping (`status_led.c`)
- 🔴 RED = DISABLED
- 🟡 YELLOW = DETACHED
- 🟠 ORANGE = CHILD
- 🟢 GREEN = ROUTER (และ override จาก MQTT_CONNECTED)
- 🔵 BLUE = LEADER

## 4. ที่ทำงานได้แล้ว (verified)

- ✅ Wi-Fi STA test mode → MQTT publish ตรงๆ ผ่าน Wi-Fi (verified end-to-end ใน session ที่ผ่านมา)
- ✅ Approve gate: subscribe `pairing/approve/<client_id>`, NVS save `approved=1`, LED amber → green
- ✅ SHT40 read consistent 24°C / 56% RH; ส่งใน MQTT payload ทุก 5s
- ✅ Device telemetry (CPU die temp, RSSI, free heap, EUI64) → MQTT payload OK
- ✅ Thread joiner DTLS handshake (ทำได้ครั้งหนึ่งใน session)
- ✅ NAT64 IPv6 synthesis code (มี + compile ได้, แต่ยังไม่ได้ verify end-to-end เพราะ joiner ไม่ผ่าน)

## 5. ที่ติด (current blockers)

### Blocker หลัก: Device commission ติด OTBR ผิดตัว

**อาการ:**
- Device joiner success → ได้ dataset Network Name=`OpenThread-ESP` / Ext PAN ID=`dead00beef00cafe`
- แต่ OTBR ที่ user ssh เข้าและตั้ง commissioner = `10adf4da3d0ec446` (network ที่ต้องการ)
- Device reboot → load dataset เก่า → พยายาม attach OTBR ที่ extaddr ไม่อยู่แล้ว → NoAck → role DETACHED ค้าง

**ทฤษฎี:**
- มี OTBR ตัวที่ 3 ในรัศมี radio ที่:
  - มี commissioner active (PSKd อาจ wildcard ค้าง)
  - extpanid = `dead00beef00cafe` (default OpenThread example)
- หรือ OTBR ที่ user คิดว่าถอด (`OTBR_W`) ยัง power on อยู่ผ่าน UART/USB ไม่ใช่แค่ disconnect

**Test ที่ยังไม่ได้ทำ:**
- ปิด commissioner ที่ OTBR_L → clear device → re-flash → ดูว่ายังหา commissioner เจอไหม
  - ถ้าเจอ → ยืนยันมี OTBR ตัวที่ 3
- หา OTBR ตัวที่ 3 (mdns/arp scan)

### Blocker รอง: MQTT-over-Thread ไม่เคย verify end-to-end

- AF_INET workaround สำหรับ Wi-Fi mode → fail บน Thread (ไม่มี IPv4 route → "Host unreachable")
- NAT64 synthesis code ใส่ไว้แล้ว ใน `mqtt_app.c:start_client()` แต่:
  - ทำงานได้ก็ต่อเมื่อ `esp_openthread_get_nat64_prefix()` คืน OK
  - = ต้องการ device join OTBR ที่ advertise NAT64 prefix
  - = ต้องแก้ blocker หลักก่อน

## 6. Architecture decisions ที่ผ่านมา (และเหตุผล)

| Decision | เหตุผล |
|---|---|
| ใช้ Method A (Joiner via PSKd) | OTBR ส่ง dataset ให้ device อัตโนมัติ → ไม่ต้อง hardcode network key |
| `router-eligible=false` หลัง joiner success | ห้าม device promote เป็น router/leader → ไม่กลายเป็น own partition ถ้าหา parent ไม่เจอ. **สำคัญ:** ต้องตั้ง **หลัง** joiner success ไม่ใช่ก่อน |
| `FORCE_CLEAR_THREAD_CREDS` one-shot | Wipe NVS dataset ระหว่าง iteration. Set=1 → flash → boot-loop clear → set=0 → flash → joiner mode |
| `MQTT_EVENT_BEFORE_CONNECT` force AF | ESP-IDF v6.0.1 esp-tls บัค: `AF_UNSPEC + IP literal` → EAI_FAIL 202. Workaround: force `AF_INET` (Wi-Fi) หรือ `AF_INET6` (NAT64) |
| Subscribe `pairing/approve/<id>` | Approve gate ก่อน publish — รัน MQTTX publish "approve" → device save NVS + start publishing |

## 7. Lessons learned / gotchas สำคัญ

1. **`otThreadSetRouterEligible(false)` ก่อน joiner ทำ joiner discovery fail บน ESP-IDF v6.0.1** → ย้ายไปหลัง joiner success
2. **`FREERTOS_HZ=100` → `pdMS_TO_TICKS(15)` round เป็น 1 tick = 10ms** ตรงขอบ SHT40 conversion time → ใช้ `vTaskDelay(2)` (2 ticks = 20ms) ปลอดภัย
3. **`idf.py flash` บางครั้ง trigger NVS erase** ทำ config หายไป → boot เข้า provisioning mode
4. **ESP_ERR codes แยกแยะ:** `0x107 = TIMEOUT`, `0x108 = INVALID_RESPONSE (NACK)` ต่างกัน
5. **`commissioner joiner add * ...`** — shell expand `*` → quote เป็น `'*'` หรือใช้ EUI64 specific
6. **PSKd Thread spec:** 6-32 chars, digits + uppercase A-Z (no I/O/Q/Z), case-sensitive
7. **OTBR's `Error 24: Already`** = commissioner ทำงานอยู่แล้ว (OK ไม่ใช่ error)
8. **Device commission สำเร็จไม่ได้แปลว่า attach mesh สำเร็จ** — joiner ได้ dataset แต่ถ้า OTBR ที่ commission กับ OTBR ที่ active mesh ไม่ใช่ตัวเดียวกัน → DETACHED ค้าง
9. **Multiple OTBR ในรัศมี:** Joiner รับ Discovery Response คนแรกที่ตอบ → ถ้า OTBR ผิดตัวมี commissioner+PSKd matching ก็จะ join ผิดตัว
10. **Wi-Fi STA path มี esp-tls bug** กับ IP literal + AF_UNSPEC → ต้อง force AF_INET (เฉพาะ Wi-Fi mode); Thread mode ใช้ AF_INET6 + NAT64 prefix synthesis

## 8. Key values

```
PSKd (device + OTBR):     THREAD12
EUI64:                    d0cf13feffe36a2c
MQTT broker:              116.204.182.77:1883
MQTT user/pass:           pupapump / @PuPaPump
MQTT topic publish:       esp32c5/data/aa
MQTT topic subscribe:     esp32c5/cmd
Approve topic:            pairing/approve/esp32c5-d0cf13feffe3

OTBR target (ที่ต้องการ):  extpanid 10adf4da3d0ec446
OTBR ที่ device ติดผิด:    extpanid dead00beef00cafe (network "OpenThread-ESP")

Wi-Fi (test mode เดิม):    SSID "SYNHUB-OFFICE 5G" pass "Syn@tech"
```

## 9. Files key locations & commands

```bash
# Project
cd ~/Documents/esp32c5_ot_cli
source ~/esp/esp-idf/export.sh

# Build + flash
idf.py -p /dev/cu.usbserial-3120 flash

# Monitor (อย่าใช้ idf.py monitor ใน background — ใช้ pyserial)
/Users/panda/.espressif/python_env/idf6.0_py3.12_env/bin/python -c "
import serial, time
s = serial.Serial('/dev/cu.usbserial-3120', 115200, timeout=0.5)
s.setDTR(False); s.setRTS(True); time.sleep(0.1)
s.setDTR(False); s.setRTS(False)
while True:
    l = s.readline()
    if l: print(l.decode(errors='replace'), end='')
"

# OTBR ssh
ssh otbr@<OpenThread-IP>
sudo ot-ctl state                                # leader/router?
sudo ot-ctl extpanid                             # network ID
sudo ot-ctl commissioner state                   # active/disabled
sudo ot-ctl commissioner joiner table            # ดู joiners + PSKd
sudo ot-ctl commissioner joiner add d0cf13feffe36a2c THREAD12   # specific EUI64
```

## 10. แนะนำสำหรับ session ใหม่

### Option A — Debug ต่อ Method A
1. Verify จำนวน OTBR จริงในรัศมี (scan LAN / disable suspicious ones)
2. Stop commissioner ที่ OTBR_L → clear device → ดูว่ายัง commission ได้ไหม → ถ้าได้ = มีตัวที่ 3 จริง
3. Physically isolate ให้เหลือ OTBR_L ตัวเดียว → device จะ join ถูกตัว

### Option B — Switch ไป Method B (Hardcoded Dataset)
1. ขอ HEX dataset จริงของ OTBR_L (`sudo ot-ctl dataset active -x`)
2. Hardcode ใน device → ไม่ผ่าน commissioner เลย
3. ตัด issue เรื่อง multi-OTBR commissioner ออก

### Option C — Rebuild approach
- ถ้าจะเริ่มใหม่ ตัด complexity ออก:
  - ตัด NAT64 synthesis ออก → ใช้ hostname (เช่น `broker.example.com`) แทน IP literal → DNS64 hook จัดการให้
  - หรือ commission device ครั้งเดียวด้วย dataset ที่ตั้งใจ แล้ว lock NVS

## 11. คนทำ + dates

- session ก่อนๆ: 2026-05-21 ถึง 2026-06-04
- Project ไม่ใช่ git repo → ไม่มี commit history; backup config via memory ที่ `/Users/panda/.claude/projects/-Users-panda-Documents-esp32c5-ot-cli/memory/`
