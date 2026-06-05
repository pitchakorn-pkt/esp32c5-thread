# ESP32-C5 Thread + MQTT — สรุปโปรเจค (สำหรับนักศึกษาฝึกงาน)

> เอกสารสรุปทั้งโปรเจค: เป้าหมาย, ขั้นตอนพัฒนา (Phase 0-8), ปัญหา+วิธี debug, และบทเรียน
> ใช้อ่านย้อนหลัง / นำเสนอ

---

## 1. โปรเจคนี้คืออะไร

ESP32-C5 ทำหน้าที่เป็น **Thread end device** อ่านเซ็นเซอร์อุณหภูมิ/ความชื้น (SHT40)
แล้วส่งข้อมูลขึ้น **MQTT broker** บนอินเทอร์เน็ต โดยวิ่งผ่าน Thread mesh → Border Router (NAT64)

```
ESP32-C5 (Thread end device)
  ├─ SHT40 sensor (I2C)  → temp / humidity
  ├─ WS2812 LED          → แสดงสถานะ (สีตาม role)
  └─ External LED        → สั่งติด/ดับผ่าน MQTT
        │ 802.15.4 (Thread)
        ▼
  OpenThread Border Router (OTBR)  ── NAT64 ──►  Internet
        ▼
  MQTT Broker (EMQX)  ──►  MQTTX / app ปลายทาง
```

**จุดเด่น:** นี่คือการ "กู้" โปรเจคเก่าที่ทำไม่สำเร็จ — โดยเฉพาะ 2 เรื่องที่เคยติด:
Thread join ติด network ผิดตัว และ MQTT-over-NAT64 ที่ต่อไม่เคยได้

---

## 2. Hardware & Environment

| รายการ | ค่า |
|---|---|
| Board | ESP32-C5 DevKit (4MB flash) |
| ESP-IDF | v6.0.1 (lock ไว้ — ห้ามเปลี่ยนกลางทาง) |
| WS2812 status LED | GPIO27 |
| External LED | GPIO25 |
| BOOT button | GPIO28 |
| I2C (SHT40 @0x44) | SDA=GPIO6, SCL=GPIO7 |
| UART0 console | GPIO11/12 (ห้ามแตะ) |
| EUI64 | `d0cf13feffe36a2c` |
| MQTT broker | EMQX `mqtt://5.223.80.173:1884` (test/test) |
| OTBR เป้าหมาย | extpanid `10adf4da3d0ec446` เท่านั้น |

---

## 3. ขั้นตอนการพัฒนา (Phase 0-8)

ทำ **ทีละ phase** — แต่ละ phase ต้องทดสอบบนฮาร์ดแวร์จริงให้ผ่านก่อน (`[VERIFIED]`)
แล้วค่อย commit + ไป phase ถัดไป

| Phase | ทำอะไร | ผ่านได้เพราะ (verification) |
|---|---|---|
| **0** | Skeleton: ตั้งโปรเจค esp32c5, OpenThread + CLI, print EUI64 | boot ไม่ crash, EUI64 ตรง, role disabled |
| **1** | Join Thread ด้วย Joiner/PSKd + **validate extended PAN ID** | join สำเร็จ + extpanid = `10adf4da3d0ec446` (ตรงเป้า) |
| **2** | Auto-rejoin จาก NVS ตอน boot | reboot 2 ครั้ง → re-attach เองจาก dataset ที่เก็บไว้ ไม่ต้อง commission ใหม่ |
| **3** | Status LED (WS2812) เปลี่ยนสีตาม role | ไล่สี 5 สีให้ดูชัด (red/yellow/orange/green/blue) |
| **4** | อ่าน SHT40 (I2C) | อ่าน ~23°C/57%RH เสถียร |
| **5** | **MQTT over NAT64** publish telemetry | เห็น payload เข้า MQTTX จริง (ตัวที่เก่าทำไม่ได้!) |
| **6** | CMD handler (`esp32c5/cmd/#`): reboot/device/status + คุม LED นอก | ยิงคำสั่งจาก broker → device ตอบถูก |
| **7** | **Web provisioning** (WiFi AP + เว็บตั้งค่า) + ปุ่ม BOOT | first boot → SoftAP → กรอกฟอร์ม → save → reboot ทำงาน |
| **8** | Hardening: SHT40 retry, CMD rejoin/reset, เพิ่ม field ใน payload | verified ทีละอัน |

### Boot flow สุดท้าย
```
เปิดเครื่อง
  └─ ยังไม่ตั้งค่า? ──YES──► WiFi AP "ESP32C5-Setup-XXXX" + เว็บกรอก broker/PSKd → save → reboot
       │NO
       ▼
  โหลด config จาก NVS
       ▼
  OpenThread: มี dataset เดิม? ─YES─► rejoin เลย   ─NO─► Joiner ด้วย PSKd (ต้องมี commissioner)
       ▼ (validate extpanid ทุกครั้ง)
  อ่าน SHT40 → publish MQTT (NAT64) ทุก N วิ → รับคำสั่งทาง MQTT
```

---

## 4. ปัญหาที่เจอ + วิธี Debug (สำคัญที่สุด)

### 🔴 Issue #1 — MQTT over NAT64 ต่อไม่ได้ (ปัญหาใหญ่สุด)

**อาการ:** `getaddrinfo() returns 202` / `esp_tls 0x8001 (CANNOT_RESOLVE_HOSTNAME)` — connect ไม่ได้เลย

**วิธี debug:**
1. เปิด log esp-tls ละเอียด → เห็นว่า fail ที่ขั้น `getaddrinfo`
2. ไล่อ่าน source ของ lwip + esp_openthread → เจอ hook `lwip_hook_dns_external_resolve`

**Root cause:** OTBR ของ esp_openthread มี lwip hook ที่ดักจับการ resolve ทุกตัว
แล้ว **ทำ DNS lookup แบบ IPv4 กับ string ที่รับมา เพื่อ synthesize NAT64 ให้เอง** —
มันออกแบบมาให้รับ **hostname หรือ IPv4 literal**

โค้ดเก่า (และครั้งแรกของเรา) ผิดคือ: ไป **synthesize IPv6 เอง** แล้วส่ง IPv6 literal เข้าไป
→ hook พยายามเอา `"fd04:...::.."` ไป DNS-resolve แบบ IPv4 → fail ตลอด

> หมายเหตุ: โปรเจคเก่าเดาว่าเป็น "บัค esp-tls" แล้วแก้ด้วย force `AF_INET6` — **ไม่ช่วย** เพราะวินิจฉัยผิดจุด

**วิธีแก้:** ส่ง **IPv4 literal ตรง ๆ** (`mqtt://5.223.80.173`) ให้ hook synthesize NAT64 เอง,
**ห้าม** force AF_INET (จะปิด hook), gate การ connect จนกว่า NAT64 prefix จะพร้อม → **ต่อได้**

---

### 🔴 Issue #2 — Thread join ติด network ผิด → DETACHED ถาวร (ปัญหาของโปรเจคเก่า)

**อาการ:** join สำเร็จ แต่ได้ network ปลอม (`dead00beef00cafe`) → reboot → attach ไม่ได้ → ค้าง

**Root cause:** มี OTBR ปลอมในรัศมีคลื่น (ค่า default ของ ot_br example) เปิด commissioner ค้าง
→ device ไป commission ผิดตัว

**วิธีแก้/กันซ้ำ:**
1. ถอด OTBR ปลอมออก (ใช้ `ot discover` ดู network ทั้งหมดในรัศมีเพื่อยืนยัน)
2. **extpanid validation** — หลัง attach ทุกครั้ง เช็คว่า `extpanid == 10adf4da3d0ec446` ไม่ตรง = ไม่ trust
3. **git commit ทุก milestone** → ของพัง revert กลับจุดที่ดีได้ (โปรเจคเก่าไม่มี git เลยกู้ไม่ได้)

---

### 🟠 Issue อื่น ๆ (เจอระหว่างทาง)

| อาการ | Root cause | วิธีแก้ |
|---|---|---|
| `joiner failed: NotFound` | "OTBR เปิด" ≠ "commissioner พร้อม" (เป็น state ชั่วคราว/มี timeout) | `commissioner start` + `joiner add <eui64> <pskd>` ก่อน join ทุกครั้ง |
| boot อ่าน dataset เก่า | `idf.py flash` ไม่ลบ NVS | clear NVS ก่อน join (flag) |
| `config_is_provisioned()` คืน true ทั้งที่ยังไม่ตั้งค่า | NVS namespace ชนกับโปรเจคเก่า (`appcfg`) | เปลี่ยนเป็น namespace เฉพาะ `c5thread` |
| `SHT40 not found 0x107` | สาย I2C หลุดตอนถอด-เสียบ USB (กายภาพ) | เสียบสายกลับ + ใส่ retry กัน NACK ชั่วคราว |
| `temp_c: null` บางครั้ง | SHT40 NACK ชั่วคราว | `vTaskDelay(2)` (รอ conversion) + retry 3 ครั้ง |
| build: `undefined reference otJoinerStart` | Joiner feature ปิด | `CONFIG_OPENTHREAD_JOINER=y` |
| build: `Failed to resolve component 'mqtt'` | esp-mqtt ย้ายออกจาก core IDF v6.0 | เพิ่ม managed dep `espressif/mqtt` |
| build: ขาด `ESP_NETIF_DEFAULT_OPENTHREAD` | ขาด include | เพิ่ม `esp_openthread_netif_glue.h` |
| build: include หาไม่เจอ หลังใส่ `PRIV_REQUIRES` | main เลิก auto-depend ทุก component | เอา `PRIV_REQUIRES` ออก (main เป็น component พิเศษ) |
| binary โตเกิน partition | เพิ่ม WiFi+httpd ทำให้ binary ~1.6MB | ขยาย flash → 4MB, factory partition → 3MB |
| serial เงียบ / `Could not open port` | pyserial ไม่ปลด RTS = ค้าง chip ใน reset / สาย USB หลุด | `setDTR(False);setRTS(False)` + ถอด-เสียบ USB |

---

## 5. บทเรียน / วิธีทำงาน (อยากให้ intern จำ)

1. **git ตั้งแต่วันแรก + commit ทุก milestone ที่ทดสอบผ่าน** — ของพังเมื่อไหร่ revert กลับได้ทันที
   (โปรเจคเก่าไม่มี git เลยกู้ไม่ได้ ต้องเริ่มใหม่หมด)
2. **ทำทีละ phase + verify บนฮาร์ดแวร์จริง** ก่อนไปต่อ — ไม่เขียนรวดเดียวทั้งหมดแล้วมา debug ทีหลัง
3. **อย่าเดา root cause — ไล่อ่าน source/log จริง** (NAT64 แก้ได้เพราะไปอ่าน lwip hook ไม่ใช่เชื่อคำเดาเก่า)
4. **ตรวจสมมติฐานเสมอ** — "OTBR เปิด" ไม่เท่ากับ "commissioner พร้อม", "flash" ไม่ลบ NVS
5. **lock เวอร์ชัน toolchain** (ESP-IDF v6.0.1) — กัน API เปลี่ยนกลางทาง
6. **มี guardrail** — extpanid validation, retry, git revert — กันพลาดซ้ำ

---

## 6. ผลลัพธ์สุดท้าย (สถานะปัจจุบัน)

**MQTT topics**
- Publish (data): `esp32c5/data/aa/<eui64>` ทุก N วินาที
- Subscribe (cmd): `esp32c5/cmd/#`

**Payload ตัวอย่าง**
```json
{"id":"esp32c5-d0cf13feffe3","eui64":"d0cf13feffe36a2c","ext_addr":"eeaa675970d6686a",
 "role":"child","rloc":"0x800a","partition":"0x2defb104","net":"OpenThread-8879",
 "panid":"0x8879","channel":25,"ext_panid":"10adf4da3d0ec446",
 "temp_c":23.95,"rh_pct":57.90,"cpu_temp":31.1,"rssi":-74,
 "heap_free":168164,"heap_min":165252,"uptime":16}
```

**คำสั่ง MQTT** (publish ไป `esp32c5/cmd`)
| payload | ผล |
|---|---|
| `{"cmd":"reboot"}` | รีบูท |
| `{"cmd":"rejoin"}` | ล้าง Thread dataset → join ใหม่ (ต้องมี commissioner) |
| `{"cmd":"reset"}` | factory reset → กลับหน้า web setup |
| `{"cmd":"device"}` | publish telemetry ทันที |
| `{"cmd":"led","on":true/false}` | LED นอก (GPIO25) ติด/ดับ |

**ปุ่ม BOOT:** กดค้าง 5-10 วิ = re-provision · 10 วิ+ = factory reset

**LED:** WS2812 (GPIO27) = สถานะ role · External (GPIO25) = สั่งผ่าน MQTT

---

## 7. ทำต่อ / Debug checklist

**เปิด session ทำต่อ — อ่าน 3 ไฟล์นี้:**
- `CLAUDE.md` — กฎ + hardware + env + phase plan
- `docs/PROGRESS.md` — สถานะแต่ละ phase + decisions
- `docs/DEBUG_NOTES.md` — เทียบเก่า-ใหม่ + รายละเอียด root cause

**เจอปัญหา → ดูตรงไหน:**
- MQTT `0x8001`/`getaddrinfo 202` → ส่ง IPv4 literal ไหม? NAT64 prefix มาหรือยัง? อย่า force AF_INET
- role ค้าง detached → commissioner active? extpanid ตรง? ใช้ `ot discover`
- `joiner NotFound` → ตั้ง `commissioner joiner add` แล้วยัง
- serial เงียบ → ปลด RTS/DTR
- sensor null → SHT40 NACK / สายหลุด

**สิ่งที่ทำต่อได้ (ยังไม่ทำ):** LED บอกตอน MQTT หลุด, auto-recover ถ้า detached นาน,
ลดขนาด binary สำหรับ production, OTA update, MQTTS (TLS)

---
*ESP-IDF v6.0.1 · ทุก phase commit เป็น `[VERIFIED]` ใน git*
