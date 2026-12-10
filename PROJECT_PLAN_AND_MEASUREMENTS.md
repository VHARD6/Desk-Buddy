# ESP32-C3 "Keychain Buddy" — Production Master Plan & Engineering Blueprint (v2.1)

A technical reference manual, validated Bill of Materials (BOM), CAD clearance specifications, power optimization budget, and wiring schematics for building a multi-day battery life DIY ESP32-C3 Keychain Buddy.

---

## 1. Physical Specifications & Power Estimates

> [!NOTE]
> All current draw and battery life figures are **design target estimates**. Final real-world values must be verified with a multimeter on your assembled bench harness.

```
 +--------------------------------------------------------------------------+
 |                      CORE PHYSICAL & ELECTRICAL SPECS                    |
 +-----------------------+--------------------------------------------------+
 | Enclosure Footprint   | 50.00 mm (W) × 50.00 mm (H) × 23.00 mm (Depth)   |
 | Total Height w/ Loop  | 58.49 mm (Integrated 4.5 mm keyring loop)       |
 | Wall Thickness        | 2.50 mm (Sides & Bottom), 3.70 mm (Top Rim)      |
 | Clear Internal Bay    | 45.00 mm (W) × 37.00 mm (H) × 17.85 mm (Depth)   |
 | Screw Boss Setup      | 4 Top/Bottom bosses (Full 45.0 mm lateral width) |
 | Total Assembled Mass  | ~48 grams (estimated with 1000 mAh LiPo)         |
 | Microcontroller       | ESP32-C3 SuperMini (RISC-V @ 80 MHz, Wi-Fi/BLE)  |
 | Screen                | 1.3" Monochrome OLED (SH1106 / SSD1306, 128×64)  |
 | Motion Sensing        | MPU-6050 (Accelerometer-Only Mode @ 0.5 mA)      |
 | Audio                 | Bare Piezo Disc driven in Push-Pull (GPIO 7 & 8) |
 | Battery & Charging    | 1000 mAh 3.7V Li-Po (KP 403450) + Type-C TP4056  |
 | Reverse Protection    | 1N5819 Schottky Diode (Blocks USB 5V Back-feed)  |
 +-----------------------+--------------------------------------------------+
```

### Estimated Energy Consumption Budget

| Operational State | Subsystem Current Draw | Daily Duty Cycle | Energy Consumed |
| :--- | :--- | :---: | :---: |
| **Active Screen-On** | ESP32-C3 (@ 80 MHz, Wi-Fi OFF): ~17 mA<br>1.3" OLED (@ 50% contrast): ~9 mA<br>MPU-6050 (Accel-only, Gyro OFF): ~0.5 mA<br>**Total Active: ~26.5 mA** | **3.0 Hours / day** | **79.5 mAh / day** |
| **Pocket Walking Filter** | Two-stage wake: MPU wakes MCU for 60ms to verify gesture, OLED stays OFF. (~15 mA for 60ms) | ~100 pocket jostles/day | ~0.3 mAh / day |
| **Deep Sleep Standby** | SuperMini LDO Quiescent + ESP32 RTC: ~80–100 µA<br>MPU-6050 Motion Wake: ~10 µA<br>OLED Sleep (`sleepOn()`): ~2 µA<br>Power LEDs (Desoldered): 0 µA<br>**Total Standby: ~100 µA (0.1 mA)** | **21.0 Hours / day** | **2.1 mAh / day** |
| **Wi-Fi Time Sync** | 80 mA for 5 seconds (Only on cold boot or USB power) | Periodic / Boot | < 0.2 mAh |
| **ESTIMATED TOTAL DRAIN** | | | **~82.1 mAh / day** |

$$\text{Estimated Battery Life} = \frac{1000\text{ mAh} \times 0.80\text{ (usable capacity)}}{82.1\text{ mAh/day}} \approx \mathbf{9.7\text{ DAYS}}$$
*(Under continuous pocket agitation without two-stage filtering, active screen time may rise to 6–8h/day, yielding **~3.5 to 4.5 days**).*

---

## 2. Complete Bill of Materials (BOM)

| Component | Hardware Specification | SKU / Part | Est. Price (INR) | Source |
| :--- | :--- | :---: | :---: | :--- |
| **Microcontroller** | ESP32-C3 SuperMini (HW-466B, Unsoldered) | `05247` | ₹230 | [Hubtronics Link](https://hubtronics.in/esp32-c3-super-mini-unsoldered) |
| **Display** | 1.3" SH1106 I2C OLED (128×64, White) | `03664` | ₹225 | [Hubtronics Link](https://hubtronics.in/1.3inch-oled-display-module-white) |
| **Rechargeable Battery** | KP 403450 3.7V 1000mAh Li-Po Cell | `04639` / `07923` | ₹249 | [Hubtronics Link](https://hubtronics.in/kp-403450-3-7v-1000mah-lipo-rechargeable-battery) |
| **Charging Module** | TP4056 Type-C with DW01A Battery Protection | `03138` | ₹29 | [Hubtronics Link](https://hubtronics.in/tp4056-battery-charger-module-type-c) |
| **Motion Sensor** | MPU-6050 (GY-521 6-DoF Accelerometer + Gyro) | `06611` | ₹110 | [Hubtronics Link](https://hubtronics.in/gy-521-mpu-6050-gyro-accelerometer-module) |
| **Power Switch** | SS12F23 Mini Right-Angle Slide Switch (SPDT) | `05731` | ₹8 | [Hubtronics Link](https://hubtronics.in/ss12f23-slide-switch-ra) |
| **Audio Transducer** | Bare Piezoelectric Ceramic Disc (15 mm – 20 mm) | Passive Piezo | ₹15 | Local Electronics / Robu |
| **Schottky Diode** | 1N5819 (or SS14 SMD) Low $V_f$ Diode | 1N5819 | ₹3 | Local Electronics / Robu |
| **Resistors** | 2.4 kΩ SMD (for $R_{PROG}$) + 2× 470 kΩ (Battery ADC) | 0805 / 0603 | ₹5 | Electronics Shop |

---

## 3. CAD Enclosure Architecture (`case_1000mah.stl`)

### Real CAD Measurements:
* **Outer Enclosure:** $50.00\text{ mm} \times 50.00\text{ mm} \times 23.00\text{ mm}$ (corner bevels extend to $52.00\text{ mm}$).
* **Solid Wall Thickness:** **$2.50\text{ mm}$ on sides and bottom, $3.70\text{ mm}$ on top** (rugged impact protection).
* **Screw Boss Placement (Top/Bottom Walls):**
  * Top bosses centered at $Y = 74.0\text{ mm}$, $X = 1.5\text{ mm}$ and $21.0\text{ mm}$.
  * Bottom bosses centered at $Y = 37.0\text{ mm}$, $X = 1.5\text{ mm}$ and $21.0\text{ mm}$.
  * **Lateral Width: 100% WIDE OPEN across the entire $45.00\text{ mm}$ cavity!** The $34.0\text{ mm}$ battery and $35.4\text{ mm}$ OLED have $> 10\text{ mm}$ of total side margin.
* **Plate Rim Margins (`plate_1000mah.stl`):**
  * Lateral margins to side edges: **$12.55\text{ mm}$** (massive solid plastic buffer).
  * Top rim: **$3.32\text{ mm}$** solid plastic.
  * Bottom rim: **$2.08\text{ mm}$** solid plastic. (Zero edge-blowout risk when tightening screws).
* **Fastener Specification:** M2 machine screws ($M2 \times 5\text{mm}$ or $M2 \times 6\text{mm}$) self-tapping into $1.90\text{ mm}$ pilot holes.
* **OLED Mounting:** Since central posts are removed, secure the OLED module firmly against the front bezel shelf using thin double-sided acrylic tape along its PCB borders.

---

## 4. Master Schematic & Wiring Blueprint

```mermaid
flowchart TD
    USB["Single External USB-C Port"] -->|Native Port on Board| ESP["ESP32-C3 SuperMini"]
    
    ESP -->|5V Pin (5.0V USB)| TP_IN["TP4056 IN+ Pad"]
    ESP -->|GND Pin| TP_GND["TP4056 IN- Pad"]
    
    TP4056["TP4056 Board"] <-->|B+ / B-| LIPO["1000 mAh LiPo Cell"]
    TP4056 -->|OUT-| GND["Common GND"]
    TP4056 -->|OUT+| SW["SS12F23 Slide Switch"]
    SW -->|ON| DIODE["1N5819 Schottky Diode"]
    DIODE -->|Blocks USB Back-feed| PIN_5V["ESP32-C3 5V Pin"]

    LIPO -->|Battery Monitoring| DIVIDER["470k + 470k Resistor Divider"]
    DIVIDER --> ADC["GPIO 1 (ADC1 Battery Read)"]

    ESP -->|GPIO 5 SCL| I2C_SCL["I2C SCL (OLED + MPU-6050)"]
    ESP -->|GPIO 6 SDA| I2C_SDA["I2C SDA (OLED + MPU-6050)"]
    MPU["MPU-6050 INT"] -->|Motion Wake| WAKE["GPIO 3 (RTC Wake Pin)"]
    
    ESP -->|GPIO 7 (Phase 1)| PIEZO_A["Bare Piezo Disc Terminal 1"]
    ESP -->|GPIO 8 (Phase 2)| PIEZO_B["Bare Piezo Disc Terminal 2"]
```

### Pin Allocation Table

| Pin | Connected Signal | Hardware Subsystem | Design Rationale |
| :---: | :--- | :--- | :--- |
| **GPIO 5** | OLED `SCL` + MPU-6050 `SCL` | I2C Clock (400 kHz) | Shared I2C bus (35 FPS cap) |
| **GPIO 6** | OLED `SDA` + MPU-6050 `SDA` | I2C Data | Shared I2C bus |
| **GPIO 3** | MPU-6050 `INT` | Motion Wake Interrupt | **RTC Wake Pin:** Wakes MCU from Deep Sleep |
| **GPIO 7** | Piezo Disc Terminal A | PWM Audio Output | Non-strapping pin |
| **GPIO 8** | Piezo Disc Terminal B | PWM Antiphase Output | **Push-pull drive:** 6.6V p-p gives 2× volume |
| **GPIO 1** | 470k / 470k Divider | Battery Voltage ADC | Disables Wi-Fi if battery < 3.65V |
| **GPIO 4** | Auxiliary Tactile Button | Spare Hardware Input | Reserved for physical input / setup mode |
| **3.3V** | OLED `VCC` + MPU-6050 `VCC` | Regulated Power | Sourced from ESP32 onboard LDO |
| **GND** | All module grounds + MPU `AD0` | System Ground | Tying AD0 to GND sets I2C address to `0x68` |

---

## 5. Critical Assembly & Safety Instructions

1. **Charge Current Resistor Mod ($R_{PROG}$):**
   * **Do NOT parallel.** You must **desolder the stock 1.2 kΩ resistor on Pin 2 and replace it with a 2.4 kΩ SMD resistor** to reduce charging to 500 mA.
   * *Thermal Isolation:* At 500 mA, the TP4056 still dissipates $\approx 0.65\text{ W}$ of heat. Mount it against the perimeter wall insulated with Kapton tape, away from the LiPo cell pouch.
   * *Charging Rule:* Always switch the slide switch OFF while charging so the TP4056 can terminate cleanly at $C/10$.
2. **Piezo Transducer Mounting:**
   * Do not use foam tape (which dampens sound waves). Bond the brass disc firmly to the inside surface of [`plate_1000mah.stl`](file:///c:/Games/esp32%20keychain/plate_1000mah.stl) using a thin film of rigid cyanoacrylate (Superglue/Fevikwik) or 2-part epoxy so the plastic plate vibrates as the acoustic speaker.
3. **Diode Voltage Drop & Battery Cutoff:**
   * The 1N5819 diode drops $\approx 0.30\text{V}$. When the battery drops to $3.65\text{V}$, the voltage reaching the LDO is $3.35\text{V}$.
   * The firmware locks out high-power Wi-Fi operations when battery voltage drops below $3.65\text{V}$ to prevent rail sag brownout.
4. **Desoldering Parasitic LEDs:**
   * Knock off the SMD resistor adjacent to the red power LED on both the ESP32-C3 SuperMini and the GY-521 boards to eliminate the continuous $3.0\text{ mA}$ parasitic drain.

---

## 6. Software Architecture (`KeychainBuddy.ino`)

The complete production sketch is located at [`c:\Games\esp32 keychain\KeychainBuddy\KeychainBuddy.ino`](file:///c:/Games/esp32%20keychain/KeychainBuddy/KeychainBuddy.ino).

### Key Features:
* **Two-Stage Pocket Wake:** Motion triggers the MPU interrupt on GPIO 3, waking the MCU for 60ms with the **screen OFF**. If acceleration deltas indicate normal walking jostle ($< 14,000$ jerk), it returns to deep sleep immediately. Only deliberate gestures (shakes or double taps) light up the display.
* **Accelerometer-Only Mode:** Powers down the MPU-6050 gyroscope to save $3.4\text{ mA}$.
* **Push-Pull Piezo Audio:** Inverted phase driving on GPIO 7 and 8 gives $6.6\text{V}_{p-p}$ volume output.
* **15-Second Screen Timeout:** Minimizes accidental on-time.
* **35 FPS Rendering:** Accurately matches the physical I2C 400 kHz full-frame transfer limit.

---

## 7. Project File Directory

* 🗜️ **Refined Case Model:** [`case_1000mah.stl`](file:///c:/Games/esp32%20keychain/case_1000mah.stl)
* 🗜️ **Refined Backplate Model:** [`plate_1000mah.stl`](file:///c:/Games/esp32%20keychain/plate_1000mah.stl)
* 💻 **Production Firmware Code:** [`KeychainBuddy.ino`](file:///c:/Games/esp32%20keychain/KeychainBuddy/KeychainBuddy.ino)
* 🌐 **Interactive 3D Workbench:** [`Interactive_Assembly_Viewer.html`](file:///c:/Games/esp32%20keychain/Interactive_Assembly_Viewer.html)
