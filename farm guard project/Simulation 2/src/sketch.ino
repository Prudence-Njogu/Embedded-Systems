// =============================================================================
// FarmGuard Team03 — Phase 2: Connectivity & RTOS
// Person M: WiFi + MQTT + FreeRTOS added on top of Person P's firmware
// Board: XIAO ESP32-S3
// Broker: broker.hivemq.com (public, no auth)
// Topic: farmguard/team03/telemetry
// =============================================================================

#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// ─────────────────────────────────────────────
// WiFi credentials (Wokwi simulation uses its
// built-in virtual WiFi — no real AP needed)
// ─────────────────────────────────────────────
#define WIFI_SSID   "Wokwi-GUEST"   // Wokwi built-in virtual AP
#define WIFI_PASS   ""               // no password on Wokwi guest

// ─────────────────────────────────────────────
// MQTT broker
// ─────────────────────────────────────────────
#define MQTT_BROKER   "broker.hivemq.com"
#define MQTT_PORT     1883
#define MQTT_CLIENT   "farmguard-team03-esp32"   // must be unique per session

// MQTT Topics
#define TOPIC_TELEMETRY  "farmguard/team03/telemetry"
#define TOPIC_ALERTS     "farmguard/team03/alerts"
#define TOPIC_COMMANDS   "farmguard/team03/commands"

// ─────────────────────────────────────────────
// Pin definitions (same as Person P)
// ─────────────────────────────────────────────
#define LED_PIN    D10
#define BUTTON_PIN D1
#define SOIL_PIN   D0
#define RELAY_PIN  D8

// ─────────────────────────────────────────────
// Timing
// ─────────────────────────────────────────────
#define SENSOR_INTERVAL_MS   2000   // read sensors every 2 s (P's original)
#define PUBLISH_INTERVAL_MS  10000  // publish to MQTT every 10 s (M's requirement)
#define BLINK_INTERVAL_MS    500

// ─────────────────────────────────────────────
// Global state
// ─────────────────────────────────────────────
WiFiClient   wifiClient;
PubSubClient mqttClient(wifiClient);

unsigned long lastBlink   = 0;
unsigned long lastSensor  = 0;
unsigned long lastPublish = 0;

bool ledState   = false;
bool pumpState  = false;
unsigned long pumpStartTime = 0;

// Simulated sensor values (from Person P)
float simTemp  = 25.0;
float simHum   = 65.0;
float simSoil  = 45.0;
float simWater = 55.0;

// Shared snapshot written by sensor task, read by network task
// Protected with a simple mutex
SemaphoreHandle_t dataMutex;
float snapTemp, snapHum, snapSoil, snapWater;
bool  snapPump;
unsigned long snapUptime;

// ─────────────────────────────────────────────
// Forward declarations
// ─────────────────────────────────────────────
void connectWiFi();
void connectMQTT();
void mqttCallback(char* topic, byte* payload, unsigned int length);
void publishTelemetry();
void publishAlert(const char* message);
void updateSensors();

// FreeRTOS task handles
TaskHandle_t networkTaskHandle  = NULL;
TaskHandle_t watchdogTaskHandle = NULL;

// =============================================================================
// SETUP
// =============================================================================
void setup() {
  Serial.begin(115200);

  pinMode(LED_PIN,    OUTPUT);
  pinMode(BUTTON_PIN, INPUT_PULLUP);
  pinMode(RELAY_PIN,  OUTPUT);
  digitalWrite(LED_PIN,   LOW);
  digitalWrite(RELAY_PIN, LOW);

  randomSeed(analogRead(SOIL_PIN));

  // Boot log JSON (as per P's spec, extended with firmware version & connectivity)
  StaticJsonDocument<200> boot;
  boot["device"]   = "FarmGuard";
  boot["id"]       = MQTT_CLIENT;
  boot["firmware"] = "2.0.0-M";
  boot["status"]   = "boot";
  boot["wifi"]     = WIFI_SSID;
  boot["broker"]   = MQTT_BROKER;
  serializeJson(boot, Serial);
  Serial.println();

  // Create mutex for sensor snapshot
  dataMutex = xSemaphoreCreateMutex();

  // Connect WiFi & MQTT synchronously before spawning tasks
  connectWiFi();
  mqttClient.setServer(MQTT_BROKER, MQTT_PORT);
  mqttClient.setCallback(mqttCallback);
  connectMQTT();

  // ── FreeRTOS Tasks ──────────────────────────────
  // NetworkTask: handles MQTT keep-alive, publishes every 10 s
  xTaskCreate(
    [](void*) {
      for (;;) {
        if (!mqttClient.connected()) {
          connectMQTT();
        }
        mqttClient.loop();

        // Publish every PUBLISH_INTERVAL_MS
        if (millis() - lastPublish >= PUBLISH_INTERVAL_MS) {
          lastPublish = millis();
          publishTelemetry();
        }

        vTaskDelay(pdMS_TO_TICKS(100));  // yield to other tasks
      }
    },
    "NetworkTask",      // name
    8192,               // stack size (bytes) — needs room for JSON + TLS
    NULL,               // parameter
    1,                  // priority
    &networkTaskHandle  // handle
  );

  // WatchdogTask: monitors WiFi & MQTT health, logs to Serial
  xTaskCreate(
    [](void*) {
      for (;;) {
        vTaskDelay(pdMS_TO_TICKS(5000));   // check every 5 s

        StaticJsonDocument<128> wd;
        wd["task"]    = "watchdog";
        wd["uptime"]  = millis() / 1000;
        wd["wifi"]    = (WiFi.status() == WL_CONNECTED) ? "OK" : "DOWN";
        wd["mqtt"]    = mqttClient.connected() ? "OK" : "DOWN";
        wd["heap"]    = esp_get_free_heap_size();

        serializeJson(wd, Serial);
        Serial.println();

        // Trigger WiFi re-connect if link dropped
        if (WiFi.status() != WL_CONNECTED) {
          Serial.println("{\"watchdog\":\"WiFi lost, reconnecting\"}");
          connectWiFi();
        }
      }
    },
    "WatchdogTask",      // name
    4096,                // stack size
    NULL,                // parameter
    1,                   // priority
    &watchdogTaskHandle  // handle
  );
}

// =============================================================================
// LOOP — sensor reading & pump control (Person P's logic, unchanged)
// The FreeRTOS tasks run alongside on their own stack.
// =============================================================================
void loop() {
  // ── LED blink (always runs) ──────────────────
  if (millis() - lastBlink >= BLINK_INTERVAL_MS) {
    ledState = !ledState;
    digitalWrite(LED_PIN, ledState);
    lastBlink = millis();
  }

  bool buttonPressed = (digitalRead(BUTTON_PIN) == LOW);

  // ── BUTTON PRESSED: manual override ──────────
  if (buttonPressed) {
    if (!pumpState) {
      pumpState = true;
      digitalWrite(RELAY_PIN, HIGH);
      Serial.println("{\"event\":\"manual_override\",\"pump\":\"on\",\"data\":\"paused\"}");
      publishAlert("Manual override: pump ON");
    }
  }
  // ── AUTO MODE ────────────────────────────────
  else {
    if (pumpState && pumpStartTime == 0) {
      // Returning from manual override
      pumpState = false;
      digitalWrite(RELAY_PIN, LOW);
      Serial.println("{\"event\":\"auto_mode\",\"pump\":\"off\",\"data\":\"streaming\"}");
    }

    // Read sensors every 2 s
    if (millis() - lastSensor >= SENSOR_INTERVAL_MS) {
      lastSensor = millis();
      updateSensors();

      // Print local JSON to Serial (same as P)
      StaticJsonDocument<200> doc;
      doc["temp"]   = serialized(String(simTemp,  1));
      doc["hum"]    = serialized(String(simHum,   1));
      doc["soil"]   = serialized(String(simSoil,  1));
      doc["water"]  = serialized(String(simWater, 1));
      doc["pump"]   = pumpState ? "on" : "off";
      serializeJson(doc, Serial);
      Serial.println();

      // Update shared snapshot for NetworkTask
      if (xSemaphoreTake(dataMutex, pdMS_TO_TICKS(10)) == pdTRUE) {
        snapTemp   = simTemp;
        snapHum    = simHum;
        snapSoil   = simSoil;
        snapWater  = simWater;
        snapPump   = pumpState;
        snapUptime = millis() / 1000;
        xSemaphoreGive(dataMutex);
      }

      // Automatic pump logic (P's thresholds: soil<35% AND water>20%)
      if (simSoil < 35.0 && simWater > 20.0 && !pumpState) {
        pumpState     = true;
        pumpStartTime = millis();
        digitalWrite(RELAY_PIN, HIGH);
        Serial.println("{\"pump\":\"on\",\"reason\":\"auto\"}");
        publishAlert("Auto pump ON: soil below 35%");
      }
    }

    // Auto-off after 5 s
    if (pumpState && pumpStartTime > 0 && millis() - pumpStartTime >= 5000) {
      pumpState     = false;
      pumpStartTime = 0;
      digitalWrite(RELAY_PIN, LOW);
      Serial.println("{\"pump\":\"off\",\"reason\":\"timer\"}");
    }
  }
}

// =============================================================================
// SENSOR UPDATE (Person P's logic, kept intact)
// =============================================================================
void updateSensors() {
  simTemp += random(-20, 21) / 100.0;
  simTemp  = constrain(simTemp, 22.0, 32.0);

  simHum  += random(-30, 31) / 100.0;
  simHum   = constrain(simHum, 40.0, 80.0);

  if (pumpState) {
    simSoil += random(20, 50) / 10.0;
  } else {
    simSoil -= random(5, 20) / 10.0;
  }
  simSoil  = constrain(simSoil, 10.0, 90.0);

  simWater += random(-15, 16) / 100.0;
  simWater  = constrain(simWater, 15.0, 85.0);
}

// =============================================================================
// WiFi CONNECT (with retry)
// =============================================================================
void connectWiFi() {
  Serial.print("{\"wifi\":\"connecting\",\"ssid\":\"");
  Serial.print(WIFI_SSID);
  Serial.println("\"}");

  WiFi.begin(WIFI_SSID, WIFI_PASS);

  int retries = 0;
  while (WiFi.status() != WL_CONNECTED && retries < 20) {
    delay(500);
    retries++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    StaticJsonDocument<128> w;
    w["wifi"]   = "connected";
    w["ip"]     = WiFi.localIP().toString();
    w["rssi"]   = WiFi.RSSI();
    serializeJson(w, Serial);
    Serial.println();
  } else {
    Serial.println("{\"wifi\":\"FAILED — will retry later\"}");
  }
}

// =============================================================================
// MQTT CONNECT (with retry)
// =============================================================================
void connectMQTT() {
  int retries = 0;
  while (!mqttClient.connected() && retries < 5) {
    Serial.print("{\"mqtt\":\"connecting\",\"broker\":\"");
    Serial.print(MQTT_BROKER);
    Serial.println("\"}");

    if (mqttClient.connect(MQTT_CLIENT)) {
      Serial.println("{\"mqtt\":\"connected\"}");
      // Subscribe to commands topic
      mqttClient.subscribe(TOPIC_COMMANDS);
      Serial.print("{\"mqtt\":\"subscribed\",\"topic\":\"");
      Serial.print(TOPIC_COMMANDS);
      Serial.println("\"}");
    } else {
      Serial.print("{\"mqtt\":\"FAILED\",\"rc\":");
      Serial.print(mqttClient.state());
      Serial.println(",\"retry_in\":\"3s\"}");
      delay(3000);
      retries++;
    }
  }
}

// =============================================================================
// MQTT CALLBACK — handle incoming commands
// =============================================================================
void mqttCallback(char* topic, byte* payload, unsigned int length) {
  // Null-terminate the payload
  char msg[length + 1];
  memcpy(msg, payload, length);
  msg[length] = '\0';

  Serial.print("{\"mqtt_rx\":\"");
  Serial.print(topic);
  Serial.print("\",\"payload\":");
  Serial.print(msg);
  Serial.println("}");

  // Parse command
  StaticJsonDocument<128> cmd;
  DeserializationError err = deserializeJson(cmd, msg);
  if (err) {
    Serial.println("{\"cmd_err\":\"bad JSON\"}");
    return;
  }

  // Validate command token (basic security check for K's dashboard)
  const char* token = cmd["token"];
  if (!token || strcmp(token, "fg03") != 0) {
    Serial.println("{\"cmd_err\":\"invalid token\"}");
    return;
  }

  const char* action = cmd["action"];
  if (action && strcmp(action, "PUMP_ON") == 0) {
    int duration = cmd["duration"] | 5;   // default 5 s
    if (duration > 10) duration = 10;     // cap at 10 s (safety rule)

    pumpState     = true;
    pumpStartTime = millis() - (5000 - duration * 1000UL);
    digitalWrite(RELAY_PIN, HIGH);
    Serial.print("{\"cmd\":\"PUMP_ON\",\"duration_s\":");
    Serial.print(duration);
    Serial.println("}");
  } else if (action && strcmp(action, "PUMP_OFF") == 0) {
    pumpState     = false;
    pumpStartTime = 0;
    digitalWrite(RELAY_PIN, LOW);
    Serial.println("{\"cmd\":\"PUMP_OFF\"}");
  }
}

// =============================================================================
// PUBLISH TELEMETRY — called from NetworkTask every 10 s
// =============================================================================
void publishTelemetry() {
  if (!mqttClient.connected()) return;

  // Take a snapshot of sensor data safely
  float t, h, s, w;
  bool  p;
  unsigned long up;

  if (xSemaphoreTake(dataMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    t  = snapTemp;
    h  = snapHum;
    s  = snapSoil;
    w  = snapWater;
    p  = snapPump;
    up = snapUptime;
    xSemaphoreGive(dataMutex);
  } else {
    return;  // couldn't get mutex, skip this cycle
  }

  // Build JSON payload
  StaticJsonDocument<256> doc;
  doc["device"]    = MQTT_CLIENT;
  doc["uptime_s"]  = up;
  doc["temp_c"]    = serialized(String(t, 1));
  doc["hum_pct"]   = serialized(String(h, 1));
  doc["soil_pct"]  = serialized(String(s, 1));
  doc["water_pct"] = serialized(String(w, 1));
  doc["pump"]      = p ? "on" : "off";

  char buffer[256];
  size_t n = serializeJson(doc, buffer);

  bool ok = mqttClient.publish(TOPIC_TELEMETRY, buffer, n);

  Serial.print("{\"mqtt_tx\":\"");
  Serial.print(TOPIC_TELEMETRY);
  Serial.print("\",\"ok\":");
  Serial.print(ok ? "true" : "false");
  Serial.print(",\"payload\":");
  Serial.print(buffer);
  Serial.println("}");
}

// =============================================================================
// PUBLISH ALERT
// =============================================================================
void publishAlert(const char* message) {
  if (!mqttClient.connected()) return;

  StaticJsonDocument<128> doc;
  doc["device"]  = MQTT_CLIENT;
  doc["alert"]   = message;
  doc["uptime_s"] = millis() / 1000;

  char buffer[128];
  size_t n = serializeJson(doc, buffer);
  mqttClient.publish(TOPIC_ALERTS, buffer, n);
}
