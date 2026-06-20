#include <Arduino.h>
#include <DHT.h>
#include <Adafruit_SSD1306.h>
#include <ArduinoJson.h>
#include <PubSubClient.h>
#include <WiFi.h>
#include "secrets.h"

// Hardware Configuration
#define DHTPIN 4
#define DHTTYPE DHT22
#define SOIL_PIN 1
#define PUMP_PIN 2
#define WATER_PIN 3 // Added for water level sensing mentioned in deliverables

// Edge Intelligence Constants
#define SOIL_WINDOW_SIZE 5

DHT dht(DHTPIN, DHTTYPE);
Adafruit_SSD1306 display(128, 64, &Wire, -1);

// Networking
WiFiClient espClient;
PubSubClient client(espClient);
const char* mqtt_server = "broker.hivemq.com";
const char* telemetry_topic = "farmguard/team03/telemetry";

// State variables
float soilWindow[SOIL_WINDOW_SIZE] = {0};
int soilIdx = 0;
int readingsCount = 0;
String currentEdgeState = "BOOT";
bool pumpActive = false;
unsigned long lastMsg = 0;
unsigned long pumpOffTime = 0; // Tracks when to turn off the pump
unsigned long lastHeartbeat = 0;
long lastIncomingTimestamp = 0; // For Replay Attack mitigation

// Rolling Average Implementation
float getSoilRollingAverage(float newReading) {
    soilWindow[soilIdx] = newReading;
    soilIdx = (soilIdx + 1) % SOIL_WINDOW_SIZE;
    if (readingsCount < SOIL_WINDOW_SIZE) readingsCount++;
    
    float sum = 0;
    for (int i = 0; i < readingsCount; i++) sum += soilWindow[i];
    return sum / readingsCount;
}

// Rule-based Classifier
String classifyState(float temp, float hum, float soilAvg) {
    // Sensor Fault detection (out of bounds)
    if (temp < -10 || temp > 60 || hum < 0 || hum > 100 || soilAvg < 0) {
        return "SENSOR_FAULT";
    }
    
    // Environmental Stress logic
    if (temp > 40.0) return "HEAT_STRESS";
    if (soilAvg < 30.0) return "DRY_STRESS";
    
    return "NORMAL";
}

// MQTT Callback to handle incoming commands
void callback(char* topic, byte* payload, unsigned int length) {
    JsonDocument doc;
    deserializeJson(doc, payload, length);
    
    const char* action = doc["action"];
    const char* token = doc["token"];
    int duration = doc["duration"] | 0; // Default to 0 if not provided
    long timestamp = doc["timestamp"] | 0;

    // Security Measure: Token Validation
    if (token && strcmp(token, MQTT_TOKEN) == 0) {
        // Replay Attack Mitigation: Simple timestamp sequence check
        if (timestamp <= lastIncomingTimestamp && timestamp != 0) {
            Serial.println("{\"security\":\"alert\",\"type\":\"replay_attack_detected\"}");
            return;
        }
        if (timestamp > 0) lastIncomingTimestamp = timestamp;

        if (strcmp(action, "PUMP_ON") == 0) {
            digitalWrite(PUMP_PIN, HIGH);
            pumpActive = true;
            if (duration > 0) {
                pumpOffTime = millis() + (duration * 1000);
                Serial.printf("{\"pump\":\"on\",\"reason\":\"manual\",\"duration\":%d}\n", duration);
            }
        } else if (strcmp(action, "PUMP_OFF") == 0) {
            digitalWrite(PUMP_PIN, LOW);
            pumpActive = false;
        }
    }
}

void setup_wifi() {
    delay(10);
    Serial.printf("{\"wifi\":\"connecting\",\"ssid\":\"%s\"}\n", WIFI_SSID);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    while (WiFi.status() != WL_CONNECTED) {
        delay(500);
        Serial.print(".");
    }
    Serial.printf("\n{\"wifi\":\"connected\",\"ip\":\"%s\",\"rssi\":%d}\n", 
                  WiFi.localIP().toString().c_str(), WiFi.RSSI());
}

void reconnect() {
    while (!client.connected()) {
        Serial.printf("{\"mqtt\":\"connecting\",\"broker\":\"%s\"}\n", mqtt_server);
        String clientId = "FarmGuardClient-" + String(random(0xffff), HEX);
        if (client.connect(clientId.c_str())) {
            Serial.println("{\"mqtt\":\"connected\"}");
            client.subscribe("farmguard/team03/commands");
            Serial.println("{\"mqtt\":\"subscribed\",\"topic\":\"farmguard/team03/commands\"}");
        } else {
            Serial.printf("{\"mqtt\":\"failed\",\"state\":%d}\n", client.state());
            delay(5000);
        }
    }
}

void setup() {
    Serial.begin(115200);
    
    // 1. Boot Log JSON (Deliverable requirement)
    Serial.printf("{\"device\":\"FarmGuard\",\"id\":\"farmguard-team03-esp32\",\"firmware\":\"2.0.0-M\",\"status\":\"boot\",\"wifi\":\"%s\",\"broker\":\"%s\"}\n", 
                  WIFI_SSID, mqtt_server);

    setup_wifi();
    client.setServer(mqtt_server, 1883);
    client.setCallback(callback);
    
    dht.begin();
    pinMode(PUMP_PIN, OUTPUT);
    pinMode(WATER_PIN, INPUT);
    
    if(!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
        Serial.println(F("SSD1306 allocation failed"));
    }
    display.clearDisplay();
    display.display();
}

void loop() {
    if (!client.connected()) reconnect();
    client.loop();

    unsigned long now = millis();

    // Watchdog Heartbeat (every 5 seconds)
    if (now - lastHeartbeat > 5000) {
        lastHeartbeat = now;
        Serial.printf("{\"task\":\"watchdog\",\"uptime\":%lu,\"wifi\":\"OK\",\"mqtt\":\"OK\",\"heap\":%d}\n", 
                      now/1000, ESP.getFreeHeap());
    }

    if (now - lastMsg < 2000) return;
    lastMsg = now;

    // 1. Data Acquisition
    float h = dht.readHumidity();
    float t = dht.readTemperature();
    float rawSoil = analogRead(SOIL_PIN);
    float soilPct = map(rawSoil, 4095, 1000, 0, 100); // Simple mapping
    float waterPct = map(analogRead(WATER_PIN), 0, 4095, 0, 100); 

    // 2. Edge Intelligence: Rolling Average
    float soilAvg = getSoilRollingAverage(soilPct);

    // 3. Rule-based Classification
    currentEdgeState = classifyState(t, h, soilAvg);

    // 4. Local Actuation Logic (Auto-Pump)
    if (currentEdgeState == "DRY_STRESS" && !pumpActive) {
        digitalWrite(PUMP_PIN, HIGH);
        Serial.println("{\"pump\":\"on\",\"reason\":\"auto\"}");
        pumpActive = true;
    } else if (soilAvg > 50.0 && pumpActive) {
        digitalWrite(PUMP_PIN, LOW);
        pumpActive = false;
    }

    // 4b. Timer-based Auto-Off (for Node-RED duration commands)
    if (pumpActive && pumpOffTime > 0 && millis() > pumpOffTime) {
        digitalWrite(PUMP_PIN, LOW);
        pumpActive = false;
        pumpOffTime = 0;
        Serial.println("{\"pump\":\"off\",\"reason\":\"timer\"}");
    }

    // 5. JSON Payload Construction (ArduinoJson 7)
    // Serial Log every 2s
    Serial.printf("{\"temp\":\"%.1f\",\"hum\":\"%.1f\",\"soil\":\"%.1f\",\"water\":\"%.1f\",\"pump\":\"%s\",\"state\":\"%s\"}\n", 
                  t, h, soilAvg, waterPct, pumpActive ? "on" : "off", currentEdgeState.c_str());

    // Telemetry Publish every 10s (using static counter)
    static int pubCounter = 0;
    if (++pubCounter >= 5) {
        pubCounter = 0;
        JsonDocument doc;
        doc["device"] = "farmguard-team03-esp32";
        doc["uptime_s"] = now / 1000;
        doc["temp_c"] = serialized(String(t, 1));
        doc["hum_pct"] = serialized(String(h, 1));
        doc["soil_pct"] = serialized(String(soilAvg, 1));
        doc["water_pct"] = serialized(String(waterPct, 1));
        doc["edge_state"] = currentEdgeState;
        doc["pump"] = pumpActive ? "on" : "off";

        String output;
        serializeJson(doc, output);
        client.publish(telemetry_topic, output.c_str());
    }

    // 6. Local UI Update
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(WHITE);
    display.setCursor(0,0);
    display.printf("State: %s\n", currentEdgeState.c_str());
    display.printf("Soil Avg: %.1f%%\n", soilAvg);
    display.printf("Temp: %.1f C\n", t);
    display.display();
}