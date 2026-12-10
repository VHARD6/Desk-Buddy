# Desk Buddy (Keychain Buddy OS)

A compact, single-touch **ESP32-C3** pocket keychain & desk companion running on a **1.3" SH1106 128×64 OLED** with capacitive touch input and piezo audio feedback.

---

## Features & Apps

- **Buddy Face** *(default home)* — Animated cyber-tamagotchi eyes with blinking, idle look-around, sleepy night mode (11 PM – 6 AM), and touch reactions.
- **Desk Mode** — Hybrid live clock + Spotify mini-player.
- **Spotify** — Live track/artist marquee, progress bar, Play/Pause & Next controls.
- **Live Lyrics** — Synced `.lrc` lyrics via [LRCLIB](https://lrclib.net) with smooth slide-in transitions, header equalizer bars, and Play/Pause/Next controls.
- **Clock & Date** — NTP-synced clock with 12H/24H toggle.
- **Focus Timer** — 25-minute Pomodoro countdown + Stopwatch.
- **Box Breathe** — 4-4-4-4 guided breathing ring.
- **Weather** — Auto-geolocated (`ip-api.com`) local weather via [Open-Meteo](https://open-meteo.com) with animated weather icons, feels-like, humidity, and wind speed.
- **Gallery** — Live animated monochrome flower display.
- **Games** — **Flappy Bird**, **Dino Jump**, and **Space Invaders Lite** (0 ms touch-down response).
- **Tools** — **Dice & Coin**, **Tally Counter**, and **Owner Card** ("If Found").
- **Settings** — Brightness (3 levels), Sound (ON/MUTE), Clock (12H/24H), Auto-Off (OFF/30s/60s), and Wi-Fi toggle, all persisted to NVS (`Preferences`).

---

## Hardware & Wiring

| Component | Pin / Connection |
| :--- | :--- |
| **ESP32-C3 SuperMini** | MCU |
| **1.3" I2C OLED (SH1106, 128×64)** | `SDA` → `GPIO 6`, `SCL` → `GPIO 5` (400 kHz) |
| **TTP223 Capacitive Touch** | `I/O` → `GPIO 4` |
| **Passive Piezo Buzzer** | Push-Pull → `GPIO 7` & `GPIO 8` |

*(Reserved pins for future upgrades: `GPIO 3` MPU-6050 INT, `GPIO 1` Battery ADC, `GPIO 2`/`10` TP4056 CHRG.)*

See [`piezo_oled_wiring_diagram.png`](piezo_oled_wiring_diagram.png) and [`ttp223_oled_flappy_wiring.png`](ttp223_oled_flappy_wiring.png) for visual diagrams, and [`case.stl`](case.stl) / [`plate.stl`](plate.stl) (or `*_1000mah.stl`) for the 3D-printed enclosure.

---

## Controls (Single TTP223 Touch Pad)

| Screen | Action |
| :--- | :--- |
| **Buddy Face** | **Tap:** Sparkle smile · **Double-Tap:** Cyber-glitch · **Hold (400 ms):** Open Menu |
| **Main Menu** | **Tap:** Next item · **Hold (400 ms):** Launch app |
| **Games** | **Touch Down:** Instant Flap / Jump / Shoot · **Hold (1.05 s):** Exit to Menu |
| **All Other Apps** | **Tap / Double-Tap:** App actions · **Hold (1.05 s):** Exit to Menu |

---

## Quick Start & Flashing

### 1. Install Board & Libraries
- **Board Package:** `esp32` by Espressif Systems (v3.x)
- **Libraries** (install via Arduino Library Manager):
  - `U8g2` (by olikraus)
  - `ArduinoJson` (by Benoit Blanchon, v7.x)

### 2. Configure Your Credentials
Copy the template file and fill in your own Wi-Fi, Spotify, and Owner Card details:

```bash
cp KeychainOS/secrets.example.h KeychainOS/secrets.h
```

Edit `KeychainOS/secrets.h`:
- `WIFI_SSID_1` / `WIFI_PASS_1` *(2.4 GHz only — ESP32-C3 does not support 5 GHz)*
- `SPOTIFY_CLIENT_ID`, `SPOTIFY_CLIENT_SECRET`, `SPOTIFY_REFRESH_TOKEN` *(from [Spotify Developer Dashboard](https://developer.spotify.com/dashboard))*
- `OWNER_LINE_1..4`

> `secrets.h` is listed in `.gitignore` and will never be committed.

### 3. Flash via Arduino IDE
1. Open `KeychainOS/KeychainOS.ino`.
2. Select **Board:** `ESP32C3 Dev Module`.
3. Set **Partition Scheme:** `Huge APP (3MB No OTA/1MB SPIFFS)`.
4. Set **USB CDC On Boot:** `Enabled` *(if you want Serial monitor logs over USB)*.
5. Select your **Port** and click **Upload**.

### Or Flash via `arduino-cli`
```powershell
arduino-cli compile --fqbn esp32:esp32:esp32c3:PartitionScheme=huge_app,CDCOnBoot=cdc --port COM5 --upload KeychainOS
```
