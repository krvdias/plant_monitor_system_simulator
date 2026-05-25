# Plant Management System — ESP32 Firmware

This repository contains the ESP32 firmware for the Plant Management System, built with **PlatformIO** and the **Arduino framework**. The circuit is designed for physical deployment and can also be partially simulated in the Wokwi Simulator extension.

---

## Hardware

| Component | Details |
|-----------|---------|
| **Microcontroller** | ESP32 DevKit (XX5R69) |
| **Temperature & Humidity** | DHT11 Sensor |
| **Soil Moisture** | Capacitive Soil Moisture Sensor v1.2 |
| **Rain Detection** | HW-477 v0.2 Rain Sensor Module |
| **Display** | 16×2 LCD with I2C Interface Module (addr: 0x27) |
| **Valve Control** | 5V 1-Channel Relay Module (Optocoupler) |
| **Water Valve** | 12V DC Solenoid Water Valve (Normally Closed) |
| **Power** | 12V DC Adapter → LM2596 Buck Converter → 5V |
| **Passives** | 4.7kΩ pull-up (DHT11), 1N4007 flyback diode (solenoid), 470µF cap (12V rail) |

---

## GPIO Pin Map

| GPIO | Role | Connected To |
|------|------|-------------|
| **4** | Digital I/O | DHT11 DATA (+ 4.7kΩ pull-up to 3.3V) |
| **21** | I2C SDA | LCD I2C Module — SDA |
| **22** | I2C SCL | LCD I2C Module — SCL |
| **26** | Digital Output | Relay Module — IN |
| **34** | Analog Input (input-only) | Soil Moisture Sensor — AOUT |
| **35** | Digital Input (input-only) | HW-477 Rain Sensor — DO |

> **Relay wiring:** COM → 12V+, NO → Solenoid (+), Solenoid (−) → GND.  
> **Flyback diode:** 1N4007 across solenoid coil, cathode (stripe) to (+).

---

## Key Features

- **WiFi Connectivity** — connects to local network for IoT operation.
- **Firebase Realtime Database** — pushes live sensor readings and receives remote control commands.
- **NTP Time Sync** — UTC+5:30 (IST) for scheduled watering accuracy.
- **Sensor Reading**
  - Ambient temperature & humidity via DHT11
  - Soil moisture % via Capacitive Sensor (analog, inverted: high raw = dry)
  - Rain detection via HW-477 digital output (LOW = rain)
- **Smart Valve Logic** (priority order):
  1. **Manual override** — Firebase `controls/manual_valve_on`
  2. **Rain suppression** — valve locked closed if rain detected
  3. **Scheduled watering** — time-window + moisture threshold check
  4. **Auto fallback** — waters whenever moisture < target threshold
- **LCD Display** — row 0: moisture % + temperature; row 1: valve state + rain status
- **Skip notifications** — writes reason to Firebase when watering is suppressed

---

## Firebase Data Structure

```
plant_monitor/
├── sensors/
│   ├── temperature          (float, °C)
│   ├── humidity             (float, %)
│   ├── moisture_percent     (int, 0–100)
│   ├── moisture_raw         (int, 0–4095)
│   └── is_raining           (bool)
├── controls/
│   ├── manual_valve_on      (bool)
│   ├── expected_moisture_percent (int)
│   └── valve_state          (bool, read-only — written by ESP32)
├── schedule/
│   ├── is_active            (bool)
│   ├── watering_hour        (int)
│   ├── watering_minute      (int)
│   ├── end_hour             (int)
│   └── end_minute           (int)
└── notifications/
    └── skip_message         (string)
```

---

## Software Dependencies

Managed via `platformio.ini`:

| Library | Purpose |
|---------|---------|
| `mobizt/Firebase Arduino Client Library` | Firebase RTDB read/write |
| `adafruit/DHT sensor library` | DHT11 driver |
| `adafruit/Adafruit Unified Sensor` | DHT dependency |
| `marcoschwartz/LiquidCrystal_I2C` | I2C LCD driver |
| `arduino-libraries/NTPClient` | NTP time sync |

---

## Soil Moisture Calibration

The capacitive sensor output is **inverted** (higher ADC = drier soil):

```cpp
const int MOISTURE_DRY = 4095;  // sensor in open air
const int MOISTURE_WET = 1500;  // sensor submerged in water
```

Adjust these constants in `main.cpp` after measuring your specific sensor in air and in wet soil.

---

## Getting Started

1. **Open the project** in VS Code with the PlatformIO extension installed.
2. **Update credentials** in `src/main.cpp`:
   - `WIFI_SSID` / `WIFI_PASSWORD`
   - `API_KEY` / `DATABASE_URL` (from your Firebase project settings)
3. **Build & Upload** via PlatformIO (`pio run --target upload`) or use the Wokwi Simulator for testing.
4. **See wiring** in [`circuit_wiring_guide.md`](circuit_wiring_guide.md) for full connection details.

> **Wokwi note:** HW-477, LM2596, solenoid valve, and 1N4007 are not available in Wokwi.  
> The `diagram.json` substitutes closest available components for simulation only.
