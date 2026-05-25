#include <WiFi.h>
#include <Firebase_ESP_Client.h>
#include <NTPClient.h>
#include <WiFiUdp.h>
#include <DHT.h>
#include <LiquidCrystal_I2C.h>

// Provide the token generation process info.
#include "addons/TokenHelper.h"
// Provide the RTDB payload printing info and other helper functions.
#include "addons/RTDBHelper.h"

// ------------------------------------------------------------------
// WIFI CONFIGURATION
// ------------------------------------------------------------------
#define WIFI_SSID     "Wokwi-GUEST"
#define WIFI_PASSWORD ""

// ------------------------------------------------------------------
// FIREBASE CONFIGURATION
// ------------------------------------------------------------------
#define API_KEY      "AIzaSyBXrIKZFpPov5XCQ1ONltQJgbAweip9Sw8"
#define DATABASE_URL "https://plant-monitor-system-default-rtdb.asia-southeast1.firebasedatabase.app"

FirebaseData fbdo;
FirebaseAuth auth;
FirebaseConfig config;

// ------------------------------------------------------------------
// PIN DEFINITIONS  (matched to physical circuit diagram)
// ------------------------------------------------------------------

// DHT11 — GPIO 4  (4.7kΩ pull-up to 3.3V on DATA line)
#define DHTPIN  4
#define DHTTYPE DHT11
DHT dht(DHTPIN, DHTTYPE);

// Capacitive Soil Moisture Sensor v1.2 — GPIO 34 (analog, input-only)
// Output: HIGH (~4095) = DRY, LOW (~1500) = WET  → inverted map
#define MOISTURE_PIN 34
const int MOISTURE_DRY  = 4095;  // calibrate in open air
const int MOISTURE_WET  = 1500;  // calibrate submerged in water

// HW-477 v0.2 Rain Sensor — GPIO 35 (digital, input-only)
// DO: LOW when rain detected (module pulls down)
#define RAIN_PIN 35

// 5V Relay Module — GPIO 26 (HIGH = relay energized = valve OPEN)
#define RELAY_PIN 26

// LCD 16x2 with I2C module — I2C address 0x27 (try 0x3F if no display)
LiquidCrystal_I2C lcd(0x27, 16, 2);

// ------------------------------------------------------------------
// NTP TIME CLIENT  (UTC +5:30 → IST)
// ------------------------------------------------------------------
WiFiUDP ntpUDP;
const long utcOffsetInSeconds = 19800; // 5.5 * 3600
NTPClient timeClient(ntpUDP, "pool.ntp.org", utcOffsetInSeconds, 60000);

// ------------------------------------------------------------------
// TIMING
// ------------------------------------------------------------------
unsigned long sendDataPrevMillis = 0;
const long updateInterval = 5000; // ms

// ------------------------------------------------------------------
// STATE VARIABLES
// ------------------------------------------------------------------
bool manualValveOn    = false;
int  expectedMoisture = 50;   // %

int  scheduleStartHour = 8;
int  scheduleStartMin  = 0;
int  scheduleEndHour   = 8;
int  scheduleEndMin    = 15;
bool scheduleActive    = false;

// ------------------------------------------------------------------
// LCD UPDATE
// ------------------------------------------------------------------
void updateLCD(int moisture, float temp, float humidity, bool valveOn, bool raining) {
  // Row 0: M:xx% T:xx.xC
  lcd.setCursor(0, 0);
  lcd.print("M:");
  lcd.print(moisture);
  lcd.print("% T:");
  lcd.print(temp, 1);
  lcd.print("C   ");

  // Row 1: Valve: OPEN  R:YES
  lcd.setCursor(0, 1);
  lcd.print("V:");
  lcd.print(valveOn ? "OPEN " : "SHUT ");
  lcd.print("R:");
  lcd.print(raining ? "YES" : "NO ");
}

// ------------------------------------------------------------------
// SETUP
// ------------------------------------------------------------------
void setup() {
  Serial.begin(115200);

  // Relay — default OFF (valve closed)
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, LOW);

  // Rain sensor digital input (no internal pull-up, HW-477 has onboard)
  pinMode(RAIN_PIN, INPUT);

  // LCD init
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("Connecting WiFi");

  // Connect to WiFi
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Connecting to WiFi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(300);
    Serial.print(".");
  }
  Serial.println("\nWiFi Connected! IP: " + WiFi.localIP().toString());

  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("WiFi Connected");

  // NTP
  timeClient.begin();

  // Firebase
  Serial.printf("Firebase Client v%s\n\n", FIREBASE_CLIENT_VERSION);
  config.api_key      = API_KEY;
  config.database_url = DATABASE_URL;
  config.token_status_callback = tokenStatusCallback;

  if (Firebase.signUp(&config, &auth, "", "")) {
    Serial.println("Firebase Auth OK");
    lcd.setCursor(0, 1);
    lcd.print("DB Connected!   ");
  } else {
    Serial.printf("Firebase Auth Error: %s\n", config.signer.signupError.message.c_str());
    lcd.setCursor(0, 1);
    lcd.print("DB Error!       ");
  }

  Firebase.begin(&config, &auth);
  Firebase.reconnectWiFi(true);

  // DHT11
  dht.begin();

  delay(2000);
  lcd.clear();
}

// ------------------------------------------------------------------
// LOOP
// ------------------------------------------------------------------
void loop() {
  timeClient.update();

  if (Firebase.ready() &&
      (millis() - sendDataPrevMillis > updateInterval || sendDataPrevMillis == 0)) {
    sendDataPrevMillis = millis();

    // ── 1. READ SENSORS ─────────────────────────────────────────────
    float temperature = dht.readTemperature();
    float humidity    = dht.readHumidity();

    // Capacitive sensor: HIGH = dry → invert to get moisture %
    int rawMoisture     = analogRead(MOISTURE_PIN);
    int moisturePercent = map(rawMoisture, MOISTURE_DRY, MOISTURE_WET, 0, 100);
    moisturePercent     = constrain(moisturePercent, 0, 100);

    // Rain sensor: LOW when rain detected (active-low digital output)
    bool isRaining = (digitalRead(RAIN_PIN) == LOW);

    // Guard NaN
    if (isnan(temperature)) temperature = 0.0f;
    if (isnan(humidity))    humidity    = 0.0f;

    // ── 2. PUSH SENSOR DATA TO FIREBASE ─────────────────────────────
    Firebase.RTDB.setFloat(&fbdo,  "plant_monitor/sensors/temperature",    temperature);
    Firebase.RTDB.setFloat(&fbdo,  "plant_monitor/sensors/humidity",       humidity);
    Firebase.RTDB.setInt(&fbdo,    "plant_monitor/sensors/moisture_percent", moisturePercent);
    Firebase.RTDB.setBool(&fbdo,   "plant_monitor/sensors/is_raining",     isRaining);
    Firebase.RTDB.setInt(&fbdo,    "plant_monitor/sensors/moisture_raw",   rawMoisture);

    // ── 3. FETCH CONTROLS & SCHEDULE FROM FIREBASE ──────────────────
    if (Firebase.RTDB.getBool(&fbdo, "plant_monitor/controls/manual_valve_on"))
      manualValveOn = fbdo.boolData();
    if (Firebase.RTDB.getInt(&fbdo, "plant_monitor/controls/expected_moisture_percent"))
      expectedMoisture = fbdo.intData();

    if (Firebase.RTDB.getInt(&fbdo,  "plant_monitor/schedule/watering_hour"))
      scheduleStartHour = fbdo.intData();
    if (Firebase.RTDB.getInt(&fbdo,  "plant_monitor/schedule/watering_minute"))
      scheduleStartMin = fbdo.intData();
    if (Firebase.RTDB.getInt(&fbdo,  "plant_monitor/schedule/end_hour"))
      scheduleEndHour = fbdo.intData();
    if (Firebase.RTDB.getInt(&fbdo,  "plant_monitor/schedule/end_minute"))
      scheduleEndMin = fbdo.intData();
    if (Firebase.RTDB.getBool(&fbdo, "plant_monitor/schedule/is_active"))
      scheduleActive = fbdo.boolData();

    // ── 4. VALVE LOGIC ───────────────────────────────────────────────
    bool valveShouldBeOpen = false;
    String logMsg = "";

    if (manualValveOn) {
      valveShouldBeOpen = true;
      logMsg = "Manual ON";

    } else if (isRaining) {
      // Override: never water if it's raining
      valveShouldBeOpen = false;
      logMsg = "Rain detected – watering suppressed";
      Firebase.RTDB.setString(&fbdo, "plant_monitor/notifications/skip_message",
                              "Watering skipped: rain detected");

    } else if (scheduleActive) {
      int currentHour = timeClient.getHours();
      int currentMin  = timeClient.getMinutes();
      int nowMins     = currentHour * 60 + currentMin;
      int startMins   = scheduleStartHour * 60 + scheduleStartMin;
      int endMins     = scheduleEndHour   * 60 + scheduleEndMin;

      if (nowMins >= startMins && nowMins <= endMins) {
        if (moisturePercent < expectedMoisture) {
          valveShouldBeOpen = true;
          logMsg = "Scheduled watering";
        } else {
          valveShouldBeOpen = false;
          logMsg = "Scheduled window – skipped (soil OK)";
          Firebase.RTDB.setString(&fbdo, "plant_monitor/notifications/skip_message",
                                  "Watering skipped: soil moisture sufficient");
        }
      } else {
        logMsg = "Outside schedule window";
      }

    } else {
      // Auto mode: water whenever moisture drops below threshold
      valveShouldBeOpen = (moisturePercent < expectedMoisture);
      logMsg = valveShouldBeOpen ? "Auto watering" : "Auto – soil OK";
    }

    // ── 5. ACTUATE RELAY & UPDATE DISPLAY ───────────────────────────
    digitalWrite(RELAY_PIN, valveShouldBeOpen ? HIGH : LOW);
    Firebase.RTDB.setBool(&fbdo, "plant_monitor/controls/valve_state", valveShouldBeOpen);

    updateLCD(moisturePercent, temperature, humidity, valveShouldBeOpen, isRaining);

    // ── 6. SERIAL DEBUG ─────────────────────────────────────────────
    Serial.printf(
      "[%02d:%02d] T:%.1f°C H:%.1f%% | Moist:%d%%(raw:%d) Rain:%s | Valve:%s | %s\n",
      timeClient.getHours(), timeClient.getMinutes(),
      temperature, humidity,
      moisturePercent, rawMoisture,
      isRaining ? "YES" : "NO",
      valveShouldBeOpen ? "OPEN" : "CLOSED",
      logMsg.c_str()
    );
  }
}
