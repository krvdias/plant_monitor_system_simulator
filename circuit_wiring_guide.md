# Plant Management System — Circuit Wiring Guide

## Component List

| # | Component | Qty |
|---|-----------|-----|
| 1 | ESP32 (XX5R69 / DevKit) | 1 |
| 2 | Capacitive Soil Moisture Sensor v1.2 | 1 |
| 3 | DHT11 Temperature & Humidity Sensor | 1 |
| 4 | HW-477 v0.2 Rain Sensor Module | 1 |
| 5 | 16×2 LCD Display with I2C Interface Module | 1 |
| 6 | 5V 1-Channel Relay Module (Optocoupler) | 1 |
| 7 | 12V DC Solenoid Water Valve (Normally Closed) | 1 |
| 8 | 12V DC Power Adapter / Battery | 1 |
| 9 | LM2596 DC-DC Buck Converter | 1 |
| 10 | Breadboard | 1 |
| 11 | 4.7kΩ Resistor | 1 |
| 12 | 1N4007 Diode | 1 |
| 13 | 470µF Electrolytic Capacitor | 1 |

---

## Power Architecture

```
12V DC Adapter/Battery
       │
       ├──[470µF Cap across rails]──GND   (power smoothing)
       │
       └──[LM2596 Buck Converter]
              Input:  12V IN+ / IN−
              Output: 5V OUT+ / OUT−
                         │
              ┌──────────┴──────────┐
              │                     │
         ESP32 VIN (5V)       Relay Module VCC (5V)
              │
     ESP32 onboard 3.3V regulator
              │
    ┌──────────┴──────────┐
    │                     │
Soil Sensor (3.3V)   DHT11 / HW-477 / LCD I2C (3.3V)
```

> ⚠️ **NEVER** connect the 12V Solenoid directly to the ESP32 or 5V rail.
> The solenoid is switched via the relay. Relay coil = 5V. Solenoid = 12V.

---

## ESP32 GPIO Pin Assignments

| GPIO | Function | Connected To |
|------|----------|-------------|
| GPIO 34 | Analog Input (input-only) | Soil Moisture Sensor — AOUT |
| GPIO 4  | Digital I/O | DHT11 — DATA |
| GPIO 35 | Digital Input (input-only) | HW-477 — DO |
| GPIO 21 | I2C SDA | LCD I2C Module — SDA |
| GPIO 22 | I2C SCL | LCD I2C Module — SCL |
| GPIO 26 | Digital Output | Relay Module — IN |
| VIN | 5V Power Input | LM2596 OUT+ |
| 3V3 | 3.3V Output Rail | Sensors VCC |
| GND | Ground | All GND rails |

---

## Wiring Details

### LM2596 DC-DC Buck Converter
| LM2596 Pin | Connect To |
|------------|-----------|
| IN+ | 12V Adapter (+) |
| IN− | 12V Adapter (−) / GND |
| OUT+ | ESP32 VIN + Relay VCC |
| OUT− | Common GND |

> 💡 Adjust trimmer until output = **5.00V** before connecting anything.

---

### 470µF Electrolytic Capacitor
| Leg | Connect To |
|-----|-----------|
| + (long leg) | 12V rail |
| − (short leg / stripe) | GND |

---

### Capacitive Soil Moisture Sensor v1.2
| Sensor Pin | ESP32 Pin |
|------------|-----------|
| VCC | 3V3 |
| GND | GND |
| AOUT | GPIO 34 |

---

### DHT11 Sensor
| DHT11 Pin | Connect To |
|-----------|-----------|
| VCC (Pin 1) | 3V3 |
| DATA (Pin 2) | GPIO 4 AND one end of 4.7kΩ resistor |
| NC (Pin 3) | — |
| GND (Pin 4) | GND |

**4.7kΩ Pull-up Resistor:** Other end → 3V3

> ⚠️ Pull-up resistor is REQUIRED. DHT11 will fail to read without it.

---

### HW-477 v0.2 Rain Sensor
| Pin | ESP32 Pin |
|-----|-----------|
| VCC | 3V3 |
| GND | GND |
| DO  | GPIO 35 |
| AO  | Not connected |

---

### 16×2 LCD with I2C Module
| I2C Module Pin | ESP32 Pin |
|----------------|-----------|
| VCC | 5V (LM2596 Out+) |
| GND | GND |
| SDA | GPIO 21 |
| SCL | GPIO 22 |

> Default I2C address: **0x27** (some boards: 0x3F)

---

### 5V Relay Module
| Relay Pin | Connect To |
|-----------|-----------|
| VCC | 5V (LM2596 Out+) |
| GND | GND |
| IN | GPIO 26 |
| COM | 12V (+) |
| NO  | Solenoid Valve (+) |
| NC  | Not connected |

---

### 12V Solenoid Water Valve + 1N4007 Flyback Diode
| | Connect To |
|-|-----------|
| Valve (+) | Relay NO terminal |
| Valve (−) | 12V GND |
| 1N4007 Cathode (K, stripe) | Valve (+) terminal |
| 1N4007 Anode (A) | Valve (−) terminal |

> ⚠️ Flyback diode is CRITICAL. It protects the relay and ESP32 from voltage spikes
> when the solenoid de-energizes. Install it directly across the valve terminals.

---

## Full Circuit Schematic (ASCII)

```
 ┌──────────────── 12V DC POWER SUPPLY ──────────────────┐
 │ +12V                                              GND  │
 │   ├──[470µF+]──[470µF−]──GND                         │
 │   │                                                    │
 │  [LM2596]─────────────────── 5V ──┬─── Relay VCC     │
 │   IN−/OUT− ────────────────── GND ─┤                  │
 │                                    │                  │
 │                              ┌─────┴──────┐           │
 │                              │   ESP32    │           │
 │           Soil Sensor AOUT ──┤ GPIO34     │           │
 │           DHT11 DATA ────────┤ GPIO4      │           │
 │           HW-477 DO ─────────┤ GPIO35     │           │
 │           LCD SDA ───────────┤ GPIO21     │           │
 │           LCD SCL ───────────┤ GPIO22     │           │
 │           Relay IN ──────────┤ GPIO26     │           │
 │                              │ 3V3 ───────┼── Sensor VCC
 │                              │ GND ───────┼── Common GND
 │                              └────────────┘           │
 │                                                       │
 │   Relay: GPIO26──[IN][COM]──+12V ─────────────────────┤
 │                     [NO]──Solenoid(+)                 │
 │                            Solenoid(−)────────────────┘
 │                    [1N4007: K→Solenoid+, A→Solenoid−]
 └───────────────────────────────────────────────────────┘
```

---

## Assembly Checklist

- [ ] Set LM2596 output to 5V before connecting components
- [ ] Verify 470µF capacitor polarity (+12V / −GND)
- [ ] Install 4.7kΩ pull-up on DHT11 DATA pin to 3.3V
- [ ] Install 1N4007 flyback diode across solenoid valve terminals
- [ ] Relay: COM → 12V+, NO → Solenoid+, Solenoid− → GND
- [ ] Scan I2C bus to confirm LCD address (0x27 or 0x3F)
- [ ] Test relay with GPIO 26 HIGH/LOW before connecting solenoid
- [ ] Keep 12V wiring physically separate from 3.3V signal wires

---

## Wire Color Convention

| Color | Signal |
|-------|--------|
| Red | VCC / Positive power |
| Black | GND |
| Yellow | Analog signal (AOUT) |
| Green | Digital signals |
| Blue | I2C (SDA / SCL) |
| Orange | Relay control (IN) |
