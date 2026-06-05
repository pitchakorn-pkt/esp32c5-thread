# PROGRESS — ESP32-C5 Thread + MQTT

## Environment (LOCKED 2026-06-04)

| รายการ | ค่าจริงที่ตรวจได้ |
|---|---|
| ESP-IDF | **v6.0.1** (git `8c19b156`) — EIM install `~/.espressif/v6.0.1/esp-idf` |
| export | `source ~/.espressif/v6.0.1/esp-idf/export.sh` |
| idf.py --version | `ESP-IDF v6.0.1` |
| Target | `esp32c5` |
| Flash port | `/dev/cu.usbserial-3120` (ยืนยันด้วย `ls /dev/cu.*`) |
| Monitor python | `~/.espressif/python_env/idf6.0_py3.12_env/bin/python` |

> มี IDF v5.5 + ชุด v6.0.1 เก่า (`~/esp/esp-idf`, พ.ค.) อยู่ด้วย — **ใช้ EIM v6.0.1 (ติดวันนี้) เท่านั้น**.
> IDF เท่ากับโปรเจคเดิม (v6.0.1) → API ไม่เปลี่ยน, บัค esp-tls น่าจะยังมี (test ตอน Phase 5).

---

## Phase status

| Phase | งาน | สถานะ | Commit |
|---|---|---|---|
| — | repo init + CLAUDE.md + PROGRESS.md | ✅ done | `chore: init` |
| 0 | Skeleton ot_cli (esp32c5) + EUI64, build+flash | ✅ [VERIFIED] | `phase-0` |
| 1 | Join (Joiner/PSKd) + extpanid validation + clear stale NVS ก่อน join | ✅ [VERIFIED] | `phase-1` |
| 2 | Auto-rejoin จาก NVS (THREAD_FORCE_CLEAR 1→0, persist + rejoin) | ✅ [VERIFIED] | `phase-2` |
| 3 | status LED (GPIO27 WS2812) สีตาม role | ✅ [VERIFIED] | `phase-3` |
| 4 | SHT40 อ่าน T/RH (I2C 6/7, vTaskDelay(2)) | ✅ [VERIFIED] | `phase-4` |
| 5 | MQTT over NAT64 connect + publish (เห็นใน MQTTX) | ✅ [VERIFIED] | `phase-5` |
| 6 | CMD handler (sub **esp32c5/cmd/#**): reboot/device/status/read + **led on/off (ext LED GPIO25)** | ✅ [VERIFIED] | `phase-6` |
| 7 | Web provisioning (SoftAP+captive portal) + button (re-provision/factory-reset) | ✅ [VERIFIED] | `phase-7` |
| 8 | Hardening: SHT40 retry-on-NACK + MQTT cmd rejoin/reset · เพิ่มได้อีก | 🚧 in progress | `phase-8` |

สถานะ: ⬜ todo · 🚧 in progress · ✅ [VERIFIED] (เจ้าของทดสอบผ่าน)

---

## Decisions log

- **2026-06-04** Join method = **Joiner/PSKd primary** (กลับทิศจาก context2 Method B) — เพราะ OTBR ปลอมถูกถอดแล้ว.
- **2026-06-04** Topic scheme = **อิง EUI64** แบบ Context.md (`Theard/{eui64}/Rps` + `/cmd`).
- **2026-06-04** (Phase 5) เจ้าของเปลี่ยน topic publish เป็น **`esp32c5/data/aa/<eui64>`** (subscribe `esp32c5/data/aa/#`).
- **2026-06-04** (Phase 5) **NAT64 root cause แก้แล้ว:** ส่ง IPv4 literal ตรง ๆ ให้ DNS64 hook synthesize
  (ห้าม synthesize IPv6 เอง — สาเหตุที่ context2 ไม่เคยสำเร็จ). ดูกฎ #5 ใน CLAUDE.md.
- **2026-06-04** payload = id/role/rloc/partition/net/ip[]/temp_c/rh_pct/cpu_temp/rssi(parent)/heap_free/heap_min/uptime.
- **2026-06-04** **ตัด approve gate ออก** ตาม Context.md.
- **2026-06-04** โค้ดเดิม = อ่าน reference แล้วเขียนใหม่ให้สะอาด (ไม่ก๊อป).

---

## Notes

- **NVS มี 2 ก้อนแยกกัน:** Thread dataset (OpenThread เขียนเอง) กับ app config (namespace `c5thread`).
  boot → ถ้ามี dataset = auto-rejoin (ไม่ใช้ PSKd); ไม่มี = Joiner ด้วย PSKd จาก config. web provisioning เปลี่ยนแค่ app config.
- **NVS namespace ต้องเป็น `c5thread`** (ไม่ใช่ `appcfg`) — เลี่ยงชนกับ NVS ที่เหลือจากโปรเจคเก่า esp32c5_ot_cli (`appcfg`/`proved` ทำให้ misread ว่า provisioned แล้ว).
- button: กดค้าง 5-10s = re-provision (ล้างแค่ app config), 10s+ = factory reset (`nvs_flash_erase` ล้างหมดรวม dataset).
- **flash ต้องเป็น 4MB + factory 0x300000** (binary ~1.6MB หลังรวม WiFi/httpd).

## Open items / blockers

- **2026-06-04** broker เปลี่ยนเป็น **EMQX `mqtt://5.223.80.173:1884`** (test/test) — verified end-to-end (mosquitto_sub เห็น payload).
- **เฝ้าดู:** เห็น `temp_c/rh_pct: null` เป็นบางครั้ง (SHT40 read fail เป็นครั้งคราว) — ถ้าถี่ขึ้นค่อยใส่ retry-on-NACK (Phase 8).

- **Phase 1 join ทุกครั้ง** ต้องมี OTBR_L: `commissioner start` + `commissioner joiner add d0cf13feffe36a2c THREAD12 600`
  (commissioner/joiner เป็น state ชั่วคราว/มี timeout — "OTBR up" ไม่พอ). อาการ `NotFound` = commissioner ยังไม่ active.
- **RF neighbors (2026-06-04 discover):**
  - `OpenThread-8879` extpanid `10adf4da3d0ec446` ch25 = **OTBR_L เป้าหมาย** ✅
  - `ESP-BR-B404` extpanid `209523f9264f48a4` ch23 (-34dBm แรง) = **BR เพื่อนบ้าน ห้าม join** — extpanid validation กรองให้แล้ว
  - rogue `dead00beef00cafe` **หายไปแล้ว** (ไม่โผล่ใน discover). หมายเหตุ: `ot extpanid` คืน `dead00beef00cafe`
    หลัง clear NVS = ค่า *default ของ OpenThread* ในหน่วยความจำเปล่า ไม่ใช่ network จริง.

## Phase 1 evidence (2026-06-04)

```
thread_join: cleared stale persistent info: OK
thread_join: starting joiner (PSKd=THREAD12)
thread_join: joiner success — enabling Thread
Mle: Role detached -> child   (RLOC16 f001)
thread_join: role -> child
thread_join: extpanid OK (10adf4da3d0ec446) — attached to target OTBR_L
thread_join: router-eligible=false: OK
```

## Phase 0 evidence (2026-06-04)

```
app_init: Project name: esp32c5_thread / ESP-IDF: v6.0.1
cpu_start: GPIO 12 and 11 are used as console UART I/O pins
esp32c5>                                  (ot-cli prompt)
c5_thread: EUI64=d0cf13feffe36a2c role=disabled
```
