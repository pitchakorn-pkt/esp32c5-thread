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
| 1 | ot_task + Join (Joiner/PSKd) + extpanid validation + **clear stale NVS dataset ก่อน join** | 🚧 next | — |
| 2 | Auto-rejoin จาก NVS | ⬜ todo | — |
| 3 | led_task + status LED (GPIO27) | ⬜ todo | — |
| 4 | sensor_publish_task + SHT40 (I2C 6/7) | ⬜ todo | — |
| 5 | MQTT over NAT64 connect + publish | ⬜ todo | — |
| 6 | CMD handler | ⬜ todo | — |
| 7 | Web provisioning + button | ⬜ todo | — |
| 8 | Hardening / polish | ⬜ todo | — |

สถานะ: ⬜ todo · 🚧 in progress · ✅ [VERIFIED] (เจ้าของทดสอบผ่าน)

---

## Decisions log

- **2026-06-04** Join method = **Joiner/PSKd primary** (กลับทิศจาก context2 Method B) — เพราะ OTBR ปลอมถูกถอดแล้ว.
- **2026-06-04** Topic scheme = **อิง EUI64** แบบ Context.md (`Theard/{eui64}/Rps` + `/cmd`).
- **2026-06-04** **ตัด approve gate ออก** ตาม Context.md.
- **2026-06-04** โค้ดเดิม = อ่าน reference แล้วเขียนใหม่ให้สะอาด (ไม่ก๊อป).

---

## Open items / blockers

- **Stale NVS dataset:** boot Phase 0 พบ OT NetworkInfo เก่าค้างใน NVS (เหลือจากโปรเจค esp32c5_ot_cli)
  → เจ้าของสั่ง **clear ตอนต้น Phase 1** ก่อน join (CLI `factoryreset` / code clear).
- Phase 1 join จริงต้องมี **OTBR_L เปิด commissioner + `commissioner joiner add d0cf13feffe36a2c THREAD12`**.

## Phase 0 evidence (2026-06-04)

```
app_init: Project name: esp32c5_thread / ESP-IDF: v6.0.1
cpu_start: GPIO 12 and 11 are used as console UART I/O pins
esp32c5>                                  (ot-cli prompt)
c5_thread: EUI64=d0cf13feffe36a2c role=disabled
```
