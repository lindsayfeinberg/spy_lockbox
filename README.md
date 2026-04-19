# Spy Agency Lockbox

Firmware for an **ESP32-S3** “escape room” lockbox: **ILI9341** display with **LVGL**, **Wi-Fi (STA)**, and an on-device HTTP server for puzzle 1 (voice) and puzzle 4 (field terminal), plus optional **embedded leaderboard** on the same chip.

## What it does

The room runs **four puzzles in order**:

1. **Puzzle 1 — Voice / Morse**  
   The codeword is sent as **Morse on an LED** while the phone/laptop uses **`tools/phone_client`** (browser mic → local **Whisper proxy** → `POST /puzzle1/submit` on the ESP). Wi-Fi must be up; the LCD shows the ESP’s URL / IP.

2. **Puzzle 2 — Signal intercept**  
   **Buzzer** plays **N beeps per digit**, digits **1–9 only** (no 0 / no “ten beeps”). **LED** flashes for operators (+ − × ÷). Players enter a **three-digit code** from GPIO buttons matching the evaluated expression.

3. **Puzzle 3 — Memory sync**  
   GPIO **LED / button** timing puzzle (`room3_memory`).

4. **Puzzle 4 — Field terminal**  
   Laptop uses **`tools/puzzle4_client`** against the ESP; completion is **`POST /puzzle4/complete`**. The LCD shows the escape screen when done.

### Agency runs and the leaderboard

With **embedded leaderboard** (default in `sdkconfig.defaults`), the ESP serves a small **web UI** (`/`) and JSON APIs (`/api/run/start`, `/api/state`, `/api/leaderboard`, etc.) on the same HTTP port as puzzle 1.

- **Start** (call sign + room id) arms a **session** (stored in NVS), then the lockbox begins the puzzle flow. After **Start**, there is a **5 second pause** before Morse / puzzle 1 starts (time to get ready).
- **Leaderboard** rows are **per (room id, player)** with **best full-run time** in seconds; the API and page list rows **ranked fastest first** (`rank` in JSON).
- **Field terminal ESP base URL** on that page defaults from **menuconfig** (`SPY_FIELD_TERMINAL_DEFAULT_ESP_URL`); you can **edit it in the browser** for home/lab testing—value is remembered via **localStorage** (same idea as the phone/puzzle4 HTML tools).

Optional **second ESP** running **`coordinator_timer/`**: separate coordinator firmware with its own Wi-Fi, **reset URLs** per install slot, and session/leaderboard NVS—enable **`SPY_COORDINATOR_*`** on the lockbox only when not using embedded leaderboard (see `main/Kconfig.projbuild`).

## Configuration

- **Wi-Fi:** `idf.py menuconfig` → **Spy Lockbox** → SSID, password, retries; optional **static IP** (otherwise use DHCP and read **ESP ADDR** from serial / LCD).
- **Room id** must match between menuconfig and the Start form when using embedded mode.
- **`sdkconfig`** is usually gitignored; copy options into **`sdkconfig.defaults`** for defaults you want in-repo (e.g. embedded leaderboard, default field URL).

## Laptop / phone tools (not flashed to ESP)

| Path | Role |
|------|------|
| `tools/phone_client/` | Browser UI for puzzle 1 (ESP + optional Whisper proxy URL). |
| `tools/puzzle4_client/` | Browser UI for puzzle 4 (ESP base URL + OpenAI for riddles if used). |
| `tools/whisper_proxy/` | Small Node server: mic → transcription → your app. |

## Build and flash

```bash
cd spy_lockbox
idf.py set-target esp32s3
idf.py build flash monitor
```

For the standalone coordinator only:

```bash
cd coordinator_timer
idf.py set-target esp32s3  
idf.py build flash monitor
```

## Project layout (high level)

```
spy_lockbox/
├── CMakeLists.txt
├── partitions.csv
├── sdkconfig.defaults
├── main/                    # Lockbox application (puzzles, display, HTTP, optional embedded LB)
├── coordinator_timer/       # Optional separate coordinator binary
└── tools/                   # phone_client, puzzle4_client, whisper_proxy
```

## Note on targets

The stock Espressif “supported targets” table in older templates does not define this project; this firmware is developed for **ESP32-S3** with the pin map in `main/esp32s3_box_lcd_config.h` and related headers.
