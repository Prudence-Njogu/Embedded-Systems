# FarmGuard Security Architecture

## 1. Threat Model

| Threat | Vector | Impact | Mitigation |
|---|---|---|---|
| **Fake Device** | Malicious ESP32 mimics a field node | Garbage data injection / False alarms | MQTT ClientID validation & Unique MAC-based credentials |
| **Unauthorized Command** | Command injection on `commands` topic | Remote pump sabotage (water waste) | Command Tokens: Every JSON command must include a shared secret `token` |
| **Data Interception** | Eavesdropping on MQTT traffic | Privacy leak regarding crop health | Implementation of MQTTS (Port 8883) with TLS encryption |
| **Credential Leak** | Hardcoded SSID/Keys in firmware | Network compromise | Use of `WiFiManager` or Environment Variables for configuration |
| **Sensor Spoofing** | Physical signal injection at GPIO | False triggers (Dry/Heat Stress) | Rolling averages & sanity checks (Classifier: SENSOR_FAULT) |
| **Replay Attack** | Re-sending valid old commands | Unauthorized repeated actuation | Monotonically increasing timestamp validation in MQTT callback |

## 2. Documented Security Measures

### MQTT Credentials
Access to the HiveMQ broker is restricted via username/password authentication. The firmware uses separate credentials for the `telemetry` (Publisher) and `commands` (Subscriber) roles where possible.

### Command Token Validation
As seen in the firmware, every incoming command requires a `"token": "fg03"` field. Commands lacking this identifier or containing a `timestamp` less than or equal to the `lastIncomingTimestamp` are rejected to prevent unauthorized or repeated actuation.

### Private Configurations
To avoid credential leaks, the `platformio.ini` is stripped of secrets. A separate `include/secrets.h` file (git-ignored) is used to store:
- `WIFI_SSID`
- `WIFI_PASS`
- `MQTT_TOKEN`

### Resilience Logic
A **Watchdog Heartbeat** runs every 5 seconds to monitor heap memory and connectivity status. 

**Key Resilience Features:**
1. **Self-Healing Connectivity:** The system demonstrates a ~9-second recovery time from network failure to full MQTT re-subscription.
2. **Fail-safe Actuation:** If the edge classifier detects a `SENSOR_FAULT`, or if a manual pump `duration` expires, the system defaults the pump to an `OFF` state to prevent flooding or resource exhaustion.
3. **Edge Intelligence Filtering:** The 5-point rolling average prevents high-frequency oscillation (jitter) of hardware components in response to noisy sensor data.

### Topic Architecture
The system utilizes a segregated topic map (`telemetry`, `alerts`, `commands`) to ensure that control signals are isolated from data streams, facilitating easier implementation of Access Control Lists (ACLs) at the broker level.