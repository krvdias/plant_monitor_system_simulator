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
// PIN & SENSOR DEFINITIONS
// ------------------------------------------------------------------
#define DHT22_PIN 4
#define DHT11_PIN 13

DHT dht22(DHT22_PIN, DHT22);
DHT dht11(DHT11_PIN, DHT11);
DHT* activeDht = &dht22;
bool isDHT22Selected = true;

#define RAIN_PIN 5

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
const long updateInterval = 500; // Update every 0.5 seconds

// ------------------------------------------------------------------
// STATE VARIABLES
// ------------------------------------------------------------------
float latestTemp = 0.0;
float latestHum = 0.0;
unsigned long lastDhtReadPrevMillis = 0;
const unsigned long dhtReadInterval = 2000; // Read DHT sensor once every 2 seconds

bool manualValveOn = false;
int expectedMoisture = 50;

int scheduleStartHour = 8;
int scheduleStartMin = 0;
int scheduleEndHour = 8;
int scheduleEndMin = 15;
bool scheduleActive = false;

void updateLCD(int humidity, float temp, bool isRaining, bool valveOn) {
  lcd.setCursor(0, 0);
  lcd.print("H:");
  lcd.print(humidity);
  lcd.print("% T:");
  lcd.print(temp, 1);
  lcd.print("C");
  if (isRaining) {
    lcd.print(" R");
  } else {
    lcd.print("  ");
  }
  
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
  dht22.begin();
  dht11.begin();
  pinMode(RAIN_PIN, INPUT);
  
  delay(2000);
  lcd.clear();
}

void loop() {
  timeClient.update();
  
  if (Firebase.ready() && (millis() - sendDataPrevMillis > updateInterval || sendDataPrevMillis == 0)) {
    sendDataPrevMillis = millis();
    
    // --- 1. READ SENSORS ---
    // Read DHT sensors once every 2 seconds to avoid NaN / physical sampling speed limits
    if (millis() - lastDhtReadPrevMillis > dhtReadInterval || lastDhtReadPrevMillis == 0) {
      lastDhtReadPrevMillis = millis();
      float t = activeDht->readTemperature();
      float h = activeDht->readHumidity();
      
      // Check if DHT22 is not available/failed, then fallback to DHT11
      if ((isnan(t) || isnan(h)) && isDHT22Selected) {
        Serial.println("DHT22 not available or read failed. Trying DHT11 fallback...");
        activeDht = &dht11;
        isDHT22Selected = false;
        t = activeDht->readTemperature();
        h = activeDht->readHumidity();
      }
      
      if (!isnan(t)) latestTemp = t;
      if (!isnan(h)) latestHum = h;
    }
    
    // Read fast sensors (Every 500ms)
    // Read rain sensor (active low: LOW means rain)
    bool isRaining = (digitalRead(RAIN_PIN) == LOW);
    
    // Read potentiometer to simulate moisture (0-4095 mapped to 0-100%)
    int rawMoisture = analogRead(MOISTURE_PIN);
    int moisturePercent = map(rawMoisture, 0, 4095, 0, 100);
    
    // --- 2. PUSH SENSOR DATA TO FIREBASE ---
    Firebase.RTDB.setFloat(&fbdo, "plant_monitor/sensors/temperature", latestTemp);
    Firebase.RTDB.setFloat(&fbdo, "plant_monitor/sensors/humidity", latestHum);
    Firebase.RTDB.setBool(&fbdo, "plant_monitor/sensors/is_raining", isRaining);
    Firebase.RTDB.setInt(&fbdo, "plant_monitor/sensors/moisture_percent", moisturePercent);
    Firebase.RTDB.setInt(&fbdo, "plant_monitor/sensors/moisture_raw", rawMoisture);
    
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
    } else if (isRaining) {
      // Pause automatic watering when rain is detected
      valveShouldBeOpen = false;
      Firebase.RTDB.setString(&fbdo, "plant_monitor/notifications/skip_message", "Watering paused: Rain detected");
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
    Firebase.RTDB.setBool(&fbdo, "plant_monitor/controls/valve_state", valveShouldBeOpen);
    updateLCD((int)latestHum, latestTemp, isRaining, valveShouldBeOpen);
    
    // Print to Serial Monitor
    Serial.printf("Time: %02d:%02d | T: %.1fC, H: %.1f%%, Rain: %s, Moist: %d%% | Valve: %s\n", 
                  timeClient.getHours(), timeClient.getMinutes(), 
                  latestTemp, latestHum, isRaining ? "YES" : "NO", moisturePercent, 
                  valveShouldBeOpen ? "ON" : "OFF");
  }
}
