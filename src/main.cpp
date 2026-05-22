#include <WiFi.h>
#include <Firebase_ESP_Client.h>
#include <NTPClient.h>
#include <WiFiUdp.h>
#include <DHT.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <LiquidCrystal_I2C.h>

// Provide the token generation process info.
#include "addons/TokenHelper.h"
// Provide the RTDB payload printing info and other helper functions.
#include "addons/RTDBHelper.h"

// ------------------------------------------------------------------
// WOKWI WIFI CONFIGURATION
// ------------------------------------------------------------------
#define WIFI_SSID "Wokwi-GUEST"
#define WIFI_PASSWORD ""

// ------------------------------------------------------------------
// FIREBASE CONFIGURATION - PASTE YOUR KEYS HERE!
// ------------------------------------------------------------------
#define API_KEY "AIzaSyBXrIKZFpPov5XCQ1ONltQJgbAweip9Sw8"
#define DATABASE_URL "https://plant-monitor-system-default-rtdb.asia-southeast1.firebasedatabase.app"

FirebaseData fbdo;
FirebaseAuth auth;
FirebaseConfig config;

// ------------------------------------------------------------------
// PIN DEFINITIONS
// ------------------------------------------------------------------
#define DHTPIN 4
#define DHTTYPE DHT22
DHT dht(DHTPIN, DHTTYPE);

#define ONE_WIRE_BUS 5
OneWire oneWire(ONE_WIRE_BUS);
DallasTemperature sensors(&oneWire);

#define MOISTURE_PIN 34
#define RELAY_PIN 18

LiquidCrystal_I2C lcd(0x27, 16, 2);

// ------------------------------------------------------------------
// NTP TIME CLIENT (Timezone offset set to +5:30)
// ------------------------------------------------------------------
WiFiUDP ntpUDP;
const long utcOffsetInSeconds = 19800; // 5.5 hours * 3600 seconds
NTPClient timeClient(ntpUDP, "pool.ntp.org", utcOffsetInSeconds, 60000);

unsigned long sendDataPrevMillis = 0;
const long updateInterval = 5000; // Update every 5 seconds

// ------------------------------------------------------------------
// STATE VARIABLES
// ------------------------------------------------------------------
bool manualValveOn = false;
int expectedMoisture = 50;

int scheduleStartHour = 8;
int scheduleStartMin = 0;
int scheduleEndHour = 8;
int scheduleEndMin = 15;
bool scheduleActive = false;

void updateLCD(int moisture, float temp, bool valveOn) {
  lcd.setCursor(0, 0);
  lcd.print("M:");
  lcd.print(moisture);
  lcd.print("% T:");
  lcd.print(temp, 1);
  lcd.print("C   ");
  
  lcd.setCursor(0, 1);
  lcd.print("Valve: ");
  lcd.print(valveOn ? "OPEN  " : "CLOSED");
}

void setup() {
  Serial.begin(115200);
  
  // Initialize Relay
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, LOW);
  
  // Initialize LCD
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("Connecting WiFi");

  // Connect WiFi
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) {
    delay(300);
    Serial.print(".");
  }
  Serial.println();
  Serial.println("Connected to WiFi!");
  
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("WiFi Connected");

  // Start NTP
  timeClient.begin();

  // Configure Firebase
  Serial.printf("Firebase Client v%s\n\n", FIREBASE_CLIENT_VERSION);
  config.api_key = API_KEY;
  config.database_url = DATABASE_URL;
  config.token_status_callback = tokenStatusCallback; // see addons/TokenHelper.h
  
  // Anonymous sign in
  if (Firebase.signUp(&config, &auth, "", "")) {
    Serial.println("Firebase Auth Successful");
    lcd.setCursor(0, 1);
    lcd.print("DB Connected! ");
  } else {
    Serial.printf("Firebase Auth Error: %s\n", config.signer.signupError.message.c_str());
    lcd.setCursor(0, 1);
    lcd.print("DB Error!     ");
  }

  Firebase.begin(&config, &auth);
  Firebase.reconnectWiFi(true);

  // Initialize Sensors
  dht.begin();
  sensors.begin();
  
  delay(2000);
  lcd.clear();
}

void loop() {
  timeClient.update();
  
  if (Firebase.ready() && (millis() - sendDataPrevMillis > updateInterval || sendDataPrevMillis == 0)) {
    sendDataPrevMillis = millis();
    
    // --- 1. READ SENSORS ---
    float t = dht.readTemperature();
    float h = dht.readHumidity();
    
    sensors.requestTemperatures(); 
    float soilTemp = sensors.getTempCByIndex(0);
    
    // Read potentiometer to simulate moisture (0-4095 mapped to 0-100%)
    int rawMoisture = analogRead(MOISTURE_PIN);
    int moisturePercent = map(rawMoisture, 0, 4095, 0, 100);
    
    // Fallback if DHT fails
    if (isnan(t)) t = 0;
    if (isnan(h)) h = 0;
    
    // --- 2. PUSH SENSOR DATA TO FIREBASE ---
    Firebase.RTDB.setFloat(&fbdo, "plant_monitor/sensors/temperature_ambient", t);
    Firebase.RTDB.setFloat(&fbdo, "plant_monitor/sensors/humidity", h);
    Firebase.RTDB.setFloat(&fbdo, "plant_monitor/sensors/temperature_soil", soilTemp);
    Firebase.RTDB.setInt(&fbdo, "plant_monitor/sensors/moisture_percent", moisturePercent);
    
    // --- 3. FETCH CONTROLS & SCHEDULE ---
    if (Firebase.RTDB.getBool(&fbdo, "plant_monitor/controls/manual_valve_on")) manualValveOn = fbdo.boolData();
    if (Firebase.RTDB.getInt(&fbdo, "plant_monitor/controls/expected_moisture_percent")) expectedMoisture = fbdo.intData();
    
    if (Firebase.RTDB.getInt(&fbdo, "plant_monitor/schedule/watering_hour")) scheduleStartHour = fbdo.intData();
    if (Firebase.RTDB.getInt(&fbdo, "plant_monitor/schedule/watering_minute")) scheduleStartMin = fbdo.intData();
    if (Firebase.RTDB.getInt(&fbdo, "plant_monitor/schedule/end_hour")) scheduleEndHour = fbdo.intData();
    if (Firebase.RTDB.getInt(&fbdo, "plant_monitor/schedule/end_minute")) scheduleEndMin = fbdo.intData();
    if (Firebase.RTDB.getBool(&fbdo, "plant_monitor/schedule/is_active")) scheduleActive = fbdo.boolData();

    // --- 4. EVALUATE VALVE LOGIC ---
    bool valveShouldBeOpen = false;
    
    if (manualValveOn) {
      valveShouldBeOpen = true;
    } else if (scheduleActive) {
      int currentHour = timeClient.getHours();
      int currentMin = timeClient.getMinutes();
      
      int currentTotalMins = currentHour * 60 + currentMin;
      int startTotalMins = scheduleStartHour * 60 + scheduleStartMin;
      int endTotalMins = scheduleEndHour * 60 + scheduleEndMin;
      
      // If current time is within the configured Time Slot
      if (currentTotalMins >= startTotalMins && currentTotalMins <= endTotalMins) {
        if (moisturePercent < expectedMoisture) {
          valveShouldBeOpen = true; // Needs water!
        } else {
          // Send skip notification to DB
          String msg = "Skip watering because of good soil condition";
          Firebase.RTDB.setString(&fbdo, "plant_monitor/notifications/skip_message", msg);
          valveShouldBeOpen = false;
        }
      }
    } else {
      // If there are no active time slots, automatically water based on moisture
      if (moisturePercent < expectedMoisture) {
        valveShouldBeOpen = true;
      } else {
        valveShouldBeOpen = false;
      }
    }
    
    // --- 5. ACTIVATE HARDWARE ---
    digitalWrite(RELAY_PIN, valveShouldBeOpen ? HIGH : LOW);
    updateLCD(moisturePercent, t, valveShouldBeOpen);
    
    // Print to Serial Monitor
    Serial.printf("Time: %02d:%02d | T: %.1fC, H: %.1f%%, SoilT: %.1fC, Moist: %d%% | Valve: %s\n", 
                  timeClient.getHours(), timeClient.getMinutes(), 
                  t, h, soilTemp, moisturePercent, 
                  valveShouldBeOpen ? "ON" : "OFF");
  }
}
