#include <WiFi.h>
#include <Firebase_ESP_Client.h>
#include <NTPClient.h>
#include <WiFiUdp.h>
#include <DHT.h>
#include <LiquidCrystal_I2C.h>
#include <math.h>  // Required for log() used in HW-477 Steinhart-Hart equation

// Provide the token generation process info.
#include "addons/TokenHelper.h"
// Provide the RTDB payload printing info and other helper functions.
#include "addons/RTDBHelper.h"

// ==================================================================
// ACTUAL COMPONENTS USED (based on available hardware)
// ==================================================================
//
//  DEVICE / SENSOR              ESP32 PIN       NOTES
//  ──────────────────────────── ──────────────  ─────────────────────────────────────────
//  DHT11 (AM2302)               GPIO 4 (DATA)   4.7kΩ pull-up resistor: DATA → 3.3V
//  HW-477 v0.2 (NTC Temp)       GPIO 35 (AO)    Analog Output; VCC → 3.3V ONLY (not 5V!)
//  Rain Sensor (Digital)        GPIO 5  (DO)    Digital; LOW = rain detected
//  Capacitive Soil Moisture v1.2 GPIO 34 (AO)   Analog; 0–4095 mapped to 0–100%
//  5V Relay Module (Optocoupler) GPIO 18 (IN)   HIGH = Valve OPEN; 1N4007 diode on coil
//  RED LED   (Valve OFF)        GPIO 25         GPIO25 → 4.7kΩ → LED Anode → Cathode → GND
//  GREEN LED (Valve ON)         GPIO 26         GPIO26 → 4.7kΩ → LED Anode → Cathode → GND
//  16×2 LCD + I²C Module        SDA → GPIO 21   I²C Bus; VCC → 5V; GND → GND
//                               SCL → GPIO 22
//  LM2596 Buck Converter        OUT+ → VIN(5V)  IN+ from 12V; OUT+ to ESP32 VIN & relay VCC
//  12V DC Power Supply          → LM2596 IN+    Also powers 12V solenoid valve via relay NO
//  470µF Electrolytic Cap       Across 12V rail  Smooths power supply; + to 12V, - to GND
//  1N4007 Diode                 Across relay coil Cathode(stripe) → relay VCC; Anode → relay GND
// ==================================================================
//
//  RESISTOR USAGE:
//    4.7kΩ  ×1  → DHT11 DATA pin pull-up (DATA to 3.3V)
//    4.7kΩ  ×1  → RED LED current limiting (GPIO25 to LED)
//    4.7kΩ  ×1  → GREEN LED current limiting (GPIO26 to LED)
//    NOTE: LEDs will be dim with 4.7kΩ (≈0.3mA) but fully functional as indicators.
//          Ideal resistor is 220Ω–470Ω for brighter LEDs.
// ==================================================================

// ------------------------------------------------------------------
// MULTI-NETWORK WIFI CONFIGURATION
//   Tries each SSID in order. If none connect, shows "WiFi Not Connected".
// ------------------------------------------------------------------
struct WiFiNetwork {
  const char* ssid;
  const char* password;
};

// Priority order: Wokwi-GUEST → Test-Student → Vishan's A04
WiFiNetwork wifiNetworks[] = {
  { "Wokwi-GUEST",   ""            },  // Wokwi simulator (no password)
  { "Test-Student",  "BCI#campus"  },  // BCI campus student network
  { "Vishan's A04",  "vishandias"  }   // Personal hotspot fallback
};
const int wifiNetworkCount = 3;

// ------------------------------------------------------------------
// FIREBASE CONFIGURATION
// ------------------------------------------------------------------
#define API_KEY      "AIzaSyBXrIKZFpPov5XCQ1ONltQJgbAweip9Sw8"
#define DATABASE_URL "https://plant-monitor-system-default-rtdb.asia-southeast1.firebasedatabase.app"

FirebaseData fbdo;
FirebaseAuth auth;
FirebaseConfig config;

// ------------------------------------------------------------------
// PIN & SENSOR DEFINITIONS
// ------------------------------------------------------------------

// DHT11 (AM2302) — ONLY ONE DHT sensor used (DHT22 removed)
// Wiring: VCC → 3.3V | GND → GND | DATA → GPIO4 (with 4.7kΩ pull-up to 3.3V)
#define DHT11_PIN  4
DHT dht11(DHT11_PIN, DHT11);

// HW-477 v0.2 NTC Thermistor (Analog Temperature Sensor)
// Wiring: VCC → 3.3V | GND → GND | AO → GPIO 35
// WARNING: Use 3.3V only — 5V will damage ESP32 ADC pin!
#define HW477_PIN        35       // Analog Output → ADC1 CH7 (input-only pin, safe for ADC)
#define HW477_R_FIXED    10000.0  // Fixed resistor on module voltage divider = 10 kΩ
#define HW477_BETA       3950.0   // NTC Beta coefficient (B25/85)
#define HW477_T_NOMINAL  298.15   // Nominal temp = 25°C expressed in Kelvin
#define HW477_R_NOMINAL  10000.0  // Nominal resistance at 25°C = 10 kΩ
#define HW477_VCC        3.3      // ADC reference voltage (ESP32 = 3.3V)

// Rain Sensor (Digital Output)
// Wiring: VCC → 3.3V | GND → GND | DO → GPIO 5
#define RAIN_PIN     5

// Capacitive Soil Moisture Sensor v1.2 (Analog)
// Wiring: VCC → 3.3V | GND → GND | AOUT → GPIO 34
#define MOISTURE_PIN 34

// 5V Relay Module (Optocoupler isolated)
// Wiring: VCC → 5V | GND → GND | IN → GPIO 18
// HIGH = valve OPEN | LOW = valve CLOSED
// Place 1N4007 diode across valve coil: Cathode(stripe) → Valve+, Anode → Valve-
#define RELAY_PIN    18

// RED LED — Valve OFF (idle) indicator
// Wiring: GPIO 25 → 4.7kΩ resistor → LED Anode | LED Cathode → GND
#define LED_RED_PIN   25

// GREEN LED — Valve ON (watering) indicator
// Wiring: GPIO 26 → 4.7kΩ resistor → LED Anode | LED Cathode → GND
#define LED_GREEN_PIN 26

// 16×2 LCD with I²C Module (address 0x27)
// Wiring: VCC → 5V | GND → GND | SDA → GPIO 21 | SCL → GPIO 22
LiquidCrystal_I2C lcd(0x27, 16, 2);

// ------------------------------------------------------------------
// NTP TIME CLIENT (IST Timezone: UTC +5:30)
// ------------------------------------------------------------------
WiFiUDP ntpUDP;
const long utcOffsetInSeconds = 19800; // 5.5 hours × 3600 = 19800 seconds
NTPClient timeClient(ntpUDP, "pool.ntp.org", utcOffsetInSeconds, 60000);

unsigned long sendDataPrevMillis = 0;
const long updateInterval = 500; // Firebase update every 0.5 seconds

// ------------------------------------------------------------------
// STATE VARIABLES
// ------------------------------------------------------------------
float latestTemp = 0.0;
float latestHum  = 0.0;
unsigned long lastDhtReadPrevMillis = 0;
const unsigned long dhtReadInterval = 500; // DHT11 minimum safe read interval = 2 seconds

bool manualValveOn    = false;
int  expectedMoisture = 50;

int  scheduleStartHour = 8;
int  scheduleStartMin  = 0;
int  scheduleEndHour   = 8;
int  scheduleEndMin    = 15;
bool scheduleActive    = false;

// ------------------------------------------------------------------
// readHW477Temperature()
//   Reads HW-477 v0.2 NTC thermistor via ESP32 ADC (GPIO 35).
//   Converts raw ADC value → resistance → temperature (°C)
//   using the Beta (B-parameter) equation:
//     1/T = 1/T₀ + (1/B) × ln(R/R₀)
//   Returns NAN if ADC is at rail values (wiring issue).
// ------------------------------------------------------------------
float readHW477Temperature() {
  int adcValue = analogRead(HW477_PIN);

  // Reject edge values — indicates open circuit or short circuit
  if (adcValue <= 0 || adcValue >= 4095) {
    Serial.println("[HW477] ADC edge value — check sensor wiring!");
    return NAN;
  }

  // Step 1: Convert ADC → Voltage
  float voltage = adcValue * (HW477_VCC / 4095.0);

  // Step 2: Calculate thermistor resistance using voltage divider formula
  //   R_thermistor = R_fixed × (Vcc / V_adc - 1)
  float R_thermistor = HW477_R_FIXED * (HW477_VCC / voltage - 1.0);

  // Step 3: Apply Steinhart-Hart Beta equation → Kelvin → Celsius
  float steinhart  = log(R_thermistor / HW477_R_NOMINAL); // ln(R/R₀)
  steinhart       /= HW477_BETA;                           // ÷ B
  steinhart       += 1.0 / HW477_T_NOMINAL;               // + (1/T₀)
  steinhart        = 1.0 / steinhart;                      // invert → Kelvin
  steinhart       -= 273.15;                               // Kelvin → Celsius

  return steinhart;
}

// ------------------------------------------------------------------
// updateLCD()
//   Displays sensor data on 16×2 LCD.
//   Row 0: "H:XX% T:XX.XC [R]"   (R flag shown when raining)
//   Row 1: "Valve: OPEN  / CLOSED"
// ------------------------------------------------------------------
void updateLCD(int humidity, float temp, bool isRaining, bool valveOn) {
  lcd.setCursor(0, 0);
  lcd.print("H:");
  lcd.print(humidity);
  lcd.print("% T:");
  lcd.print(temp, 1);
  lcd.print("C");
  lcd.print(isRaining ? " R" : "  ");

  lcd.setCursor(0, 1);
  lcd.print("Valve: ");
  lcd.print(valveOn ? "OPEN  " : "CLOSED");
}

// ------------------------------------------------------------------
// connectToWiFi()
//   Tries each network in wifiNetworks[] with a 10-second timeout.
//   Shows progress on LCD. Returns true if connected, false if all fail.
// ------------------------------------------------------------------
bool connectToWiFi() {
  for (int i = 0; i < wifiNetworkCount; i++) {
    const char* ssid     = wifiNetworks[i].ssid;
    const char* password = wifiNetworks[i].password;

    Serial.printf("[WiFi] Trying SSID: %s ...\n", ssid);
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("WiFi Trying:");
    lcd.setCursor(0, 1);
    lcd.print(ssid);

    WiFi.disconnect(true);
    delay(100);
    WiFi.begin(ssid, password);

    // Wait up to 10 seconds for connection
    unsigned long startAttemptTime = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - startAttemptTime < 10000) {
      delay(300);
      Serial.print(".");
    }
    Serial.println();

    if (WiFi.status() == WL_CONNECTED) {
      Serial.printf("[WiFi] Connected! SSID: %s | IP: %s\n", ssid, WiFi.localIP().toString().c_str());
      lcd.clear();
      lcd.setCursor(0, 0);
      lcd.print("WiFi Connected!");
      lcd.setCursor(0, 1);
      lcd.print(ssid);
      delay(1500);
      return true;
    }

    Serial.printf("[WiFi] Failed: %s\n", ssid);
  }

  // All networks failed
  Serial.println("[WiFi] All networks failed!");
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("WiFi Not");
  lcd.setCursor(0, 1);
  lcd.print("Connected!");
  return false;
}

// ==================================================================
// SETUP
// ==================================================================
void setup() {
  Serial.begin(115200);
  Serial.println("\n[Boot] Plant Management System starting...");

  // --- Relay: initialize LOW (valve closed) ---
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, LOW);

  // --- LED indicators: RED ON at boot (valve is closed) ---
  pinMode(LED_RED_PIN,   OUTPUT);
  pinMode(LED_GREEN_PIN, OUTPUT);
  digitalWrite(LED_RED_PIN,   HIGH); // RED ON  → valve CLOSED (default state)
  digitalWrite(LED_GREEN_PIN, LOW);  // GREEN OFF

  // --- LCD Init ---
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("Plant Monitor");
  lcd.setCursor(0, 1);
  lcd.print("Booting...");
  delay(1000);

  // --- Multi-network WiFi ---
  bool wifiOk = connectToWiFi();

  if (wifiOk) {
    // NTP
    timeClient.begin();

    // Firebase
    Serial.printf("[Firebase] Client v%s\n", FIREBASE_CLIENT_VERSION);
    config.api_key               = API_KEY;
    config.database_url          = DATABASE_URL;
    config.token_status_callback = tokenStatusCallback;

    if (Firebase.signUp(&config, &auth, "", "")) {
      Serial.println("[Firebase] Auth OK");
      lcd.clear();
      lcd.setCursor(0, 0);
      lcd.print("WiFi Connected");
      lcd.setCursor(0, 1);
      lcd.print("DB Connected!  ");
    } else {
      Serial.printf("[Firebase] Auth Error: %s\n", config.signer.signupError.message.c_str());
      lcd.clear();
      lcd.setCursor(0, 0);
      lcd.print("WiFi Connected");
      lcd.setCursor(0, 1);
      lcd.print("DB Error!     ");
    }

    Firebase.begin(&config, &auth);
    Firebase.reconnectWiFi(true);
  }

  // --- DHT11 sensor init ---
  // Note: AM2302 is the wired version of DHT22 but used here as DHT11
  dht11.begin();
  Serial.println("[Sensor] DHT11 initialized on GPIO 4");

  // --- Rain sensor (digital input) ---
  pinMode(RAIN_PIN, INPUT);
  Serial.println("[Sensor] Rain sensor initialized on GPIO 5");

  // --- HW-477: analog, GPIO 35 is input-only — no pinMode needed ---
  Serial.println("[Sensor] HW-477 v0.2 ready on GPIO 35 (analog)");

  delay(2000);
  lcd.clear();
  Serial.println("[Boot] Setup complete. Entering main loop.");
}

// ==================================================================
// LOOP
// ==================================================================
void loop() {
  timeClient.update();

  if (Firebase.ready() && (millis() - sendDataPrevMillis > updateInterval || sendDataPrevMillis == 0)) {
    sendDataPrevMillis = millis();

    // ----------------------------------------------------------------
    // 1. READ SENSORS
    // ----------------------------------------------------------------

    // DHT11 — read every 2 seconds minimum (hardware constraint)
    if (millis() - lastDhtReadPrevMillis > dhtReadInterval || lastDhtReadPrevMillis == 0) {
      lastDhtReadPrevMillis = millis();

      float dhtTemp = dht11.readTemperature();
      float dhtHum  = dht11.readHumidity();

      // HW-477 v0.2 — read and calculate temperature via Steinhart-Hart
      float hw477Temp = readHW477Temperature();

      // Average temperature: use both sensors if valid, otherwise fallback
      if (!isnan(dhtTemp) && !isnan(hw477Temp)) {
        latestTemp = (dhtTemp + hw477Temp) / 2.0;  // ✅ Both valid → average
        Serial.printf("[Temp] DHT11=%.1f°C | HW477=%.1f°C | Avg=%.1f°C\n",
                      dhtTemp, hw477Temp, latestTemp);
      } else if (!isnan(dhtTemp)) {
        latestTemp = dhtTemp;                        // ⚠ Only DHT11 valid
        Serial.printf("[Temp] DHT11=%.1f°C | HW477=N/A | Using DHT11 only\n", dhtTemp);
      } else if (!isnan(hw477Temp)) {
        latestTemp = hw477Temp;                      // ⚠ Only HW-477 valid
        Serial.printf("[Temp] DHT11=N/A | HW477=%.1f°C | Using HW477 only\n", hw477Temp);
      } else {
        Serial.println("[Temp] ⚠ Both sensors returned NAN — check wiring!");
        // latestTemp retains last valid value
      }

      if (!isnan(dhtHum)) latestHum = dhtHum;
    }

    // Rain sensor (fast read — every 500ms)
    // Active LOW: LOW signal = rain is detected
    bool isRaining = (digitalRead(RAIN_PIN) == LOW);

    // Soil moisture (fast read — every 500ms)
    // ADC 0–4095 mapped to 0–100%
    int rawMoisture     = analogRead(MOISTURE_PIN);
    int moisturePercent = map(rawMoisture, 0, 4095, 0, 100);

    // ----------------------------------------------------------------
    // 2. PUSH SENSOR DATA TO FIREBASE
    // ----------------------------------------------------------------
    Firebase.RTDB.setFloat(&fbdo, "plant_monitor/sensors/temperature",      latestTemp);
    Firebase.RTDB.setFloat(&fbdo, "plant_monitor/sensors/humidity",         latestHum);
    Firebase.RTDB.setBool (&fbdo, "plant_monitor/sensors/is_raining",       isRaining);
    Firebase.RTDB.setInt  (&fbdo, "plant_monitor/sensors/moisture_percent",  moisturePercent);
    Firebase.RTDB.setInt  (&fbdo, "plant_monitor/sensors/moisture_raw",      rawMoisture);

    // ----------------------------------------------------------------
    // 3. FETCH CONTROLS & SCHEDULE FROM FIREBASE
    // ----------------------------------------------------------------
    if (Firebase.RTDB.getBool(&fbdo, "plant_monitor/controls/manual_valve_on"))           manualValveOn    = fbdo.boolData();
    if (Firebase.RTDB.getInt (&fbdo, "plant_monitor/controls/expected_moisture_percent"))  expectedMoisture = fbdo.intData();

    if (Firebase.RTDB.getInt (&fbdo, "plant_monitor/schedule/watering_hour"))   scheduleStartHour = fbdo.intData();
    if (Firebase.RTDB.getInt (&fbdo, "plant_monitor/schedule/watering_minute")) scheduleStartMin  = fbdo.intData();
    if (Firebase.RTDB.getInt (&fbdo, "plant_monitor/schedule/end_hour"))        scheduleEndHour   = fbdo.intData();
    if (Firebase.RTDB.getInt (&fbdo, "plant_monitor/schedule/end_minute"))      scheduleEndMin    = fbdo.intData();
    if (Firebase.RTDB.getBool(&fbdo, "plant_monitor/schedule/is_active"))       scheduleActive    = fbdo.boolData();

    // ----------------------------------------------------------------
    // 4. VALVE LOGIC
    // ----------------------------------------------------------------
    bool valveShouldBeOpen = false;

    if (manualValveOn) {
      // Manual override from app/dashboard
      valveShouldBeOpen = true;

    } else if (isRaining) {
      // Skip watering when rain detected
      valveShouldBeOpen = false;
      Firebase.RTDB.setString(&fbdo, "plant_monitor/notifications/skip_message",
                              "Watering paused: Rain detected");

    } else if (scheduleActive) {
      // Schedule-based watering within configured time window
      int currentHour = timeClient.getHours();
      int currentMin  = timeClient.getMinutes();

      int currentTotalMins = currentHour * 60 + currentMin;
      int startTotalMins   = scheduleStartHour * 60 + scheduleStartMin;
      int endTotalMins     = scheduleEndHour   * 60 + scheduleEndMin;

      if (currentTotalMins >= startTotalMins && currentTotalMins <= endTotalMins) {
        if (moisturePercent < expectedMoisture) {
          valveShouldBeOpen = true; // Soil is dry → water!
        } else {
          Firebase.RTDB.setString(&fbdo, "plant_monitor/notifications/skip_message",
                                  "Skip: soil moisture is sufficient");
          valveShouldBeOpen = false;
        }
      }

    } else {
      // No schedule — auto-water based on moisture threshold only
      valveShouldBeOpen = (moisturePercent < expectedMoisture);
    }

    // ----------------------------------------------------------------
    // 5. ACTIVATE HARDWARE
    // ----------------------------------------------------------------

    // Relay — controls solenoid valve
    digitalWrite(RELAY_PIN, valveShouldBeOpen ? HIGH : LOW);

    // LED Indicators:
    //   Valve OPEN  (watering) → GREEN ON,  RED OFF
    //   Valve CLOSED (idle)    → RED ON,    GREEN OFF
    digitalWrite(LED_GREEN_PIN, valveShouldBeOpen ? HIGH : LOW);
    digitalWrite(LED_RED_PIN,   valveShouldBeOpen ? LOW  : HIGH);

    // Push valve state to Firebase
    Firebase.RTDB.setBool(&fbdo, "plant_monitor/controls/valve_state", valveShouldBeOpen);

    // Update LCD display
    updateLCD((int)latestHum, latestTemp, isRaining, valveShouldBeOpen);

    // Serial Monitor log
    Serial.printf("Time: %02d:%02d | T:%.1f°C H:%.1f%% Rain:%s Moist:%d%% | Valve:%s LED:%s\n",
                  timeClient.getHours(), timeClient.getMinutes(),
                  latestTemp, latestHum,
                  isRaining         ? "YES"   : "NO",
                  moisturePercent,
                  valveShouldBeOpen ? "OPEN"  : "CLOSED",
                  valveShouldBeOpen ? "GREEN" : "RED");
  }
}
