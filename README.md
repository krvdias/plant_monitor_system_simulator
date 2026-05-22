# Plant Management System - ESP32 Firmware

This repository contains the ESP32 firmware for the Plant Management System. The project is built using PlatformIO and the Arduino framework, and is currently configured to be run and simulated in Wokwi.

## Key Features

- **WiFi Connectivity**: Automatically connects to the local network to enable IoT functionality.
- **Firebase Integration**: Pushes real-time sensor data and fetches control/scheduling commands using the Firebase Realtime Database.
- **Time Synchronization**: Uses an NTP Client (set to UTC+5:30) to retrieve accurate time for scheduled watering tasks.
- **Sensor Data Collection**:
  - **Ambient Temperature & Humidity**: Measured using a DHT22 sensor.
  - **Soil Temperature**: Measured using a DS18B20 1-Wire sensor.
  - **Soil Moisture**: Read via an analog pin (simulated via potentiometer, mapped to 0-100%).
- **Smart Valve Control System**:
  - **Manual Override**: The valve can be turned on or off remotely through Firebase.
  - **Scheduled Watering**: Automatically evaluates a time slot (start and end times) retrieved from Firebase. During the schedule, it checks if the soil moisture is below the target threshold. If the soil condition is already optimal, it skips watering and logs a skip notification to Firebase.
  - **Automatic Fallback**: If no schedule is active, the system will automatically water the plant whenever the moisture drops below the expected threshold.
- **Local LCD Display**: Shows real-time metrics including soil moisture, ambient temperature, and the current state of the water valve on a 16x2 I2C LCD.

## Hardware Pinout Configuration

- **DHT22 Data**: GPIO 4
- **DS18B20 One-Wire Bus**: GPIO 5
- **Soil Moisture Sensor**: GPIO 34 (Analog)
- **Relay Module (Valve)**: GPIO 18
- **I2C LCD**: Default ESP32 I2C pins (SDA: 21, SCL: 22)

## Software Dependencies

The project uses the following libraries (managed via `platformio.ini`):
- `mobizt/Firebase Arduino Client Library for ESP8266 and ESP32`
- `adafruit/DHT sensor library`
- `adafruit/Adafruit Unified Sensor`
- `paulstoffregen/OneWire`
- `milesburton/DallasTemperature`
- `marcoschwartz/LiquidCrystal_I2C`
- `arduino-libraries/NTPClient`

## Getting Started

1. **Open the Project**: Open the `esp32_firmware` folder in Visual Studio Code with the PlatformIO extension installed.
2. **Update Configuration**: 
   - Open `src/main.cpp`.
   - Ensure the WiFi credentials (`WIFI_SSID` and `WIFI_PASSWORD`) are correct for your environment (currently configured for Wokwi simulation).
   - Verify the `API_KEY` and `DATABASE_URL` match your Firebase project setup.
3. **Build & Upload**: Use PlatformIO to compile and upload the firmware to your ESP32 board, or run the project directly using the Wokwi Simulator extension.
