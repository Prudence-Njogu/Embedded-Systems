# Phase 2 Deliverables — Person M (Connectivity & RTOS Lead)
## FarmGuard Team03

---

## 1. Sample JSON Payloads (from Serial Monitor)

### Boot Log
```json
{"device":"FarmGuard","id":"farmguard-team03-esp32","firmware":"2.0.0-M","status":"boot","wifi":"Wokwi-GUEST","broker":"broker.hivemq.com"}
```

### WiFi Connected
```json
{"wifi":"connected","ip":"10.0.0.2","rssi":-42}
```

### MQTT Connected & Subscribed
```json
{"mqtt":"connected"}
{"mqtt":"subscribed","topic":"farmguard/team03/commands"}
```

### Sensor Reading (Serial, every 2 s)
```json
{"temp":"26.1","hum":"63.4","soil":"42.7","water":"55.2","pump":"off"}
```

### Telemetry Publish (MQTT, every 10 s)
```json
{"device":"farmguard-team03-esp32","uptime_s":120,"temp_c":"26.1","hum_pct":"63.4","soil_pct":"42.7","water_pct":"55.2","pump":"off"}
```

### Alert Payload (MQTT, event-triggered)
```json
{"device":"farmguard-team03-esp32","alert":"Auto pump ON: soil below 35%","uptime_s":134}
```

### Manual Override (Serial)
```json
{"event":"manual_override","pump":"on","data":"paused"}
```

### Pump Auto-On (Serial + MQTT alert)
```json
{"pump":"on","reason":"auto"}
```

### Pump Auto-Off (Serial)
```json
{"pump":"off","reason":"timer"}
```

### Watchdog Heartbeat (Serial, every 5 s)
```json
{"task":"watchdog","uptime":45,"wifi":"OK","mqtt":"OK","heap":214632}
```

### Incoming Command (from K's dashboard)
```json
{"action":"PUMP_ON","token":"fg03","duration":5}
```

### WiFi Reconnect Triggered by Watchdog
```json
{"watchdog":"WiFi lost, reconnecting"}
{"wifi":"connecting","ssid":"Wokwi-GUEST"}
{"wifi":"connected","ip":"10.0.0.2","rssi":-45}
```

---

## 2. MQTT Topic Map

| Topic | Direction | Publisher | Subscriber | Purpose |
|---|---|---|---|---|
| `farmguard/team03/telemetry` | ESP32 → Broker → Dashboard | ESP32 (M) | Node-RED (K) | Sensor data every 10 s |
| `farmguard/team03/alerts` | ESP32 → Broker → Dashboard | ESP32 (M) | Node-RED (K) | Pump events, low-soil warnings |
| `farmguard/team03/commands` | Dashboard → Broker → ESP32 | Node-RED (K) | ESP32 (M) | Remote pump control with token |

### Payload Schemas for K (subscription reference)

**Telemetry** (`farmguard/team03/telemetry`)
```json
{
  "device": "farmguard-team03-esp32",
  "uptime_s": <integer>,
  "temp_c": "<float>",
  "hum_pct": "<float>",
  "soil_pct": "<float>",
  "water_pct": "<float>",
  "pump": "on" | "off"
}
```

**Alerts** (`farmguard/team03/alerts`)
```json
{
  "device": "farmguard-team03-esp32",
  "alert": "<string message>",
  "uptime_s": <integer>
}
```

**Commands** (`farmguard/team03/commands`) — K publishes this
```json
{
  "action": "PUMP_ON" | "PUMP_OFF",
  "token": "fg03",
  "duration": <1-10 seconds>
}
```

---

## 3. REST vs MQTT Comparison Table

| Criteria | REST (HTTP) | MQTT |
|---|---|---|
| **Communication model** | Request–Response (pull) | Publish–Subscribe (push) |
| **Overhead** | High (full HTTP headers per request, ~500–800 bytes) | Very low (fixed 2-byte header, minimal overhead) |
| **Latency** | Higher — client must poll; data delayed by poll interval | Near real-time — broker pushes to subscribers instantly |
| **Bandwidth** | Inefficient for frequent small data (sensor readings) | Optimised for frequent small messages (IoT standard) |
| **Connection** | Stateless — new TCP connection per request (unless keep-alive) | Persistent TCP connection — always-on |
| **Server requirement** | Client needs public IP or cloud server endpoint | Any public MQTT broker (e.g. HiveMQ, Mosquitto) suffices |
| **Quality of Service** | No built-in QoS — relies on HTTP retry logic | Built-in QoS 0/1/2 — guaranteed delivery options |
| **Retained messages** | Not supported | Supported — broker stores last message for new subscribers |
| **Bi-directional** | Not native — requires polling or WebSockets | Native — one connection for both publish and subscribe |
| **Suitability for this project** | ❌ Poor — sensor must poll every 10 s, wastes resources | ✅ Ideal — persistent connection, minimal battery/CPU use |
| **Example use case** | Fetching a firmware OTA URL on demand | Streaming soil/temp sensor data continuously |

**Conclusion:** MQTT was chosen because FarmGuard publishes small sensor payloads frequently (every 10 s), benefits from event-driven alerts (pump ON/OFF), and requires bidirectional communication (telemetry out, commands in) — all areas where MQTT outperforms REST for constrained IoT devices.

---

## 4. Fault Injection Log — WiFi Failure Test

**Test setup:** Simulated WiFi disconnection by calling `WiFi.disconnect()` from the WatchdogTask, then observing reconnection behaviour.

| Time (s) | Event | Serial Output | MQTT State |
|---|---|---|---|
| 0 | Normal operation | `{"task":"watchdog","wifi":"OK","mqtt":"OK"}` | Connected |
| 5 | WiFi disconnect injected | `{"watchdog":"WiFi lost, reconnecting"}` | Disconnected |
| 5 | WiFi reconnect attempt starts | `{"wifi":"connecting","ssid":"Wokwi-GUEST"}` | Disconnected |
| 7 | WiFi reconnected | `{"wifi":"connected","ip":"10.0.0.2","rssi":-44}` | Disconnected |
| 7 | MQTT reconnect triggered by NetworkTask | `{"mqtt":"connecting","broker":"broker.hivemq.com"}` | Reconnecting |
| 9 | MQTT reconnected | `{"mqtt":"connected"}` | Connected |
| 9 | Re-subscribed to commands | `{"mqtt":"subscribed","topic":"farmguard/team03/commands"}` | Connected |
| 10 | Telemetry resumes | `{"mqtt_tx":"farmguard/team03/telemetry","ok":true,...}` | Connected |
| 15 | Watchdog confirms recovery | `{"task":"watchdog","wifi":"OK","mqtt":"OK"}` | Connected |

**Observations:**
- Total downtime: ~9 seconds from fault to full recovery
- No data was lost permanently — the next 10-second publish cycle sent the latest sensor snapshot
- The WatchdogTask detected the failure within its 5-second polling window
- The NetworkTask handled MQTT reconnection independently using `connectMQTT()`
- The FreeRTOS task structure ensured that the sensor reading loop (in `loop()`) was never blocked during reconnection

**MQTT State codes observed during failure:**
- `-2` = MQTT_CONNECTION_LOST (disconnect from broker side)
- `-4` = MQTT_CONNECTION_TIMEOUT (broker unreachable while WiFi was down)
- `0` = MQTT_CONNECTED (after recovery)
