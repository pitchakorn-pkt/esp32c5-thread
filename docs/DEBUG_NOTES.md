# DEBUG NOTES — ทำไมเมื่อก่อนไม่ได้ แต่ตอนนี้ได้ (ESP32-C5 Thread + MQTT)

> สรุปทุกปัญหาที่เจอ + root cause + วิธีแก้ ไว้เปิดดูเวลา debug
> เทียบโปรเจคเก่า (`esp32c5_ot_cli` / context2) กับโปรเจคนี้

---

## สรุปสั้น: 2 ปัญหาใหญ่ของโปรเจคเก่า

| | โปรเจคเก่า (พัง) | ตอนนี้ (ได้) |
|---|---|---|
| **Thread join** | Joiner ติด OTBR ปลอม (`dead00beef00cafe`) → save dataset ผิด → DETACHED ค้างถาวร, ไม่มี git กู้ไม่ได้ | OTBR ปลอมถูกถอด + **extpanid validation** (รับเฉพาะ `10adf4da3d0ec446`) + **git ทุก [VERIFIED]** |
| **MQTT over NAT64** | ไม่เคยต่อได้ — synthesize IPv6 เองแล้วส่งให้ esp-mqtt → `getaddrinfo 202` ตลอด | **ส่ง IPv4 literal ตรง ๆ** ให้ DNS64 hook synthesize เอง → ต่อได้ |

---

## ปัญหา #1 (ใหญ่สุด): MQTT over NAT64 — `getaddrinfo() returns 202`

### อาการ
```
esp-tls: couldn't get hostname for :FD04:C87C:924A:2::74CC:B64D: getaddrinfo() returns 202
mqtt_app: ERROR type=1 sock_errno=0 esp_tls_err=0x8001   (CANNOT_RESOLVE_HOSTNAME)
```

### Root cause (กลไกจริง)
esp_openthread มี lwip hook `lwip_hook_dns_external_resolve()` (ไฟล์ `components/openthread/src/esp_openthread_dns64.c`):
- ดักจับ **ทุก** การ resolve ที่ `addrtype != IPv4` ขณะ OT เป็น default netif
- มันทำ **DNS lookup แบบ IPv4** กับ string ที่รับมา แล้วถ้าผลเป็น IPv4 → เติม NAT64 prefix เป็น IPv6 ให้
- **มันถูกออกแบบมาสำหรับ hostname หรือ IPv4 literal เท่านั้น**

โปรเจคเก่า (และโค้ดแรกของผม) ทำผิดคือ:
1. ดึง NAT64 prefix มา synthesize IPv6 เอง (`prefix + IPv4` → `FD04:...::74CC:B64D`)
2. ส่ง **IPv6 literal** นั้นเข้า esp-mqtt
3. hook เห็น addrtype ≠ IPv4 → เอา `"FD04:...::.."` ไป **DNS-resolve แบบ IPv4** → resolve ไม่ได้ (มันไม่ใช่ hostname) → `getaddrinfo 202`

> context2 เดาว่าเป็น "บัค esp-tls AF_UNSPEC + IP literal" แล้วแก้ด้วย force `AF_INET6` — **ไม่ช่วย** เพราะปัญหาไม่ได้อยู่ที่ AF hint แต่อยู่ที่ hook เอา IPv6 literal ไป DNS-resolve

### วิธีแก้ (ที่ใช้อยู่ตอนนี้)
- **ส่ง IPv4 literal ตรง ๆ** (`mqtt://5.223.80.173`) ให้ esp-mqtt — อย่า synthesize เอง
- hook จะ DNS-resolve IPv4 (numeric → ผ่านทันที) ได้ IPv4 → เติม NAT64 prefix เป็น IPv6 ให้เอง
- **ห้าม force AF_INET** (จะปิด hook เพราะ hook ข้าม addrtype==IPv4)
- gate การ connect จนกว่า `esp_openthread_get_nat64_prefix()` คืน OK (ไม่งั้น hook synthesize ไม่ได้)

ดู `main/mqtt_app.c` → `start_client()` + comment กฎ #5

---

## ปัญหา #2: Thread join ติด OTBR ผิดตัว → DETACHED ถาวร

### อาการ (เก่า)
Joiner success แต่ได้ network `OpenThread-ESP` / extpanid `dead00beef00cafe` → reboot → attach ไม่ได้ → DETACHED ค้าง

### Root cause
มี OTBR ปลอมในรัศมี (default ของ ot_br example) เปิด commissioner ค้าง → Joiner รับ Discovery Response ตัวแรกที่ตอบ → commission ผิดตัว

### วิธีแก้/กันซ้ำ
1. ถอด OTBR ปลอมออก (ยืนยันด้วย `ot discover` — ดูว่ามี extpanid อะไรในรัศมี)
2. **extpanid validation** หลัง attach ทุกครั้ง: ถ้า ≠ `10adf4da3d0ec446` → log ERROR + ไม่ trust (`main/thread_join.c`)
3. **git commit ทุก [VERIFIED]** → ของพัง revert กลับจุดดีได้

> เครื่องมือ debug: `ot discover` บน device แสดง network ทั้งหมดในรัศมี (Network Name / Extended PAN / Ch / dBm). รอบนี้เจอเพื่อนบ้าน `ESP-BR-B404` (`209523f9264f48a4`) แต่ extpanid validation กรองให้แล้ว

---

## ปัญหา #3: Joiner `NotFound` (รอบแรกที่ลอง)

### อาการ
```
thread_join: joiner failed: NotFound
```

### Root cause
**"OTBR เปิดอยู่" ≠ "commissioner พร้อมรับ joiner"** — commissioner session + รายการ joiner เป็นของชั่วคราว/มี timeout ต้องสั่งทุกครั้งก่อน join

### วิธีแก้
บน OTBR_L ก่อน join:
```bash
sudo ot-ctl commissioner start
sudo ot-ctl commissioner joiner add d0cf13feffe36a2c THREAD12 600
sudo ot-ctl commissioner state          # ต้อง active
sudo ot-ctl commissioner joiner table   # ต้องเห็น EUI64
```

---

## ปัญหา #4: stale dataset ค้างใน NVS

### อาการ
boot แล้ว log อ่าน NetworkInfo เก่า (`Read NetworkInfo {... role:child ...}`) ทั้งที่ยังไม่ join

### Root cause
`idf.py flash` **ไม่ลบ NVS partition** → dataset เก่าจากโปรเจคก่อนค้างอยู่

### วิธีแก้
Phase 1 เรียก `otInstanceErasePersistentInfo()` ตอน role=disabled ก่อน join (flag `THREAD_FORCE_CLEAR`). Phase 2 ปิด flag เพื่อ persist + auto-rejoin

> หมายเหตุ: หลัง clear NVS, `ot extpanid` คืน `dead00beef00cafe` = **ค่า default ของ OpenThread ในหน่วยความจำเปล่า** ไม่ใช่ network จริง — อย่าตกใจ

---

## ปัญหาตอน Build/Config (เก็บไว้กันเสียเวลา)

| อาการ | สาเหตุ | แก้ |
|---|---|---|
| `implicit declaration of ESP_NETIF_DEFAULT_OPENTHREAD` | ขาด include | `#include "esp_openthread_netif_glue.h"` |
| `undefined reference to otJoinerStart` | Joiner feature ปิด | `CONFIG_OPENTHREAD_JOINER=y` ใน sdkconfig.defaults |
| `Failed to resolve component 'mqtt'` | esp-mqtt ย้ายออกจาก core IDF v6.0 | เพิ่ม `espressif/mqtt: "^1.0.0"` ใน idf_component.yml |
| `includes driver/i2c_master.h provided by esp_driver_i2c` (หลังใส่ PRIV_REQUIRES) | ใส่ PRIV_REQUIRES ทำ main เลิก auto-depend ทุก component | **ลบ PRIV_REQUIRES** ออก (main พิเศษ: ไม่ระบุ requires = depend ทุกตัว) |
| แก้ sdkconfig.defaults แล้วไม่มีผล | sdkconfig ถูก generate ไปแล้ว ไม่ re-read defaults | `rm sdkconfig` แล้ว build ใหม่ |

---

## ปัญหาเครื่องมือ (pyserial monitor)

| อาการ | สาเหตุ | แก้ |
|---|---|---|
| เปิด serial แล้ว **เงียบสนิท** ไม่มี log | เปิด port โดยไม่ปลด RTS → RTS asserted ค้าง chip ใน reset | หลัง open ตั้ง `s.setDTR(False); s.setRTS(False)` (หรือ reset pulse) |
| `iter(lambda: s.readline(), b'')` หยุดทันที | readline timeout คืน `b''` = sentinel → หยุด loop | ใช้ `while time.time()<end: l=s.readline(); if l: ...` |
| `timeout` command not found (macOS) | macOS ไม่มี coreutils `timeout` | ใช้ `mosquitto_sub -W <sec>` แทน |

---

## ปัญหาที่ยังเฝ้าดู (open)

- **SHT40 อ่าน `null` เป็นครั้งคราว** (read fail/NACK นาน ๆ ที) → ถ้าถี่ขึ้นใส่ retry-on-NACK (อ่านซ้ำ 1-2 รอบ) ใน `sht40_read`

---

## Quick debug checklist (อาการ → ดูตรงไหน)

- **MQTT ต่อไม่ได้ `0x8001`/`getaddrinfo 202`** → ส่ง IPv4 literal ไหม? NAT64 prefix มาหรือยัง? force AF_INET อยู่ไหม (ห้าม)
- **role ค้าง detached** → OTBR commissioner active? extpanid ตรงไหม? ดู `ot discover`
- **joiner NotFound** → `commissioner joiner add <eui64> <pskd>` แล้วหรือยัง
- **boot อ่าน dataset เก่า** → clear NVS (THREAD_FORCE_CLEAR / ขออนุญาตก่อน)
- **serial เงียบ** → ปลด RTS/DTR
- **publish เห็น null sensor** → SHT40 read fail ครั้งนั้น (ดู log `sht40: ...failed`)
