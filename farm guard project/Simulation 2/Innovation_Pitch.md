# Innovation Pitch: FarmGuard Edge-AI

## 1. The Problem
Small-scale agriculture suffers from **30% water wastage** due to timer-based irrigation and **15% crop loss** due to late detection of environmental stressors (Heat/Dry cycles). Manual monitoring is labor-intensive and inaccurate.

## 2. The Solution
**FarmGuard Team03** provides an autonomous Edge-AI sensing node. Unlike simple sensors, it utilizes:
- **RTOS Multitasking:** Ensuring zero-latency pump response.
- **Edge Classification:** Local intelligence identifying "Heat Stress" without needing a cloud round-trip.
- **Resilient Connectivity:** Self-healing MQTT/WiFi watchdog logic.

## 3. BOM Cost (Bill of Materials)
| Item | Cost (USD) |
|---|---|
| Seeed Studio XIAO ESP32-S3 | $5.50 |
| DHT22 Temp/Hum Sensor | $3.50 |
| Capacitive Soil Moisture Sensor | $2.00 |
| SSD1306 0.96" OLED | $3.00 |
| 5V Relay & Submersible Pump | $6.00 |
| **Total Unit Cost** | **$20.00** |

## 4. Deployment Roadmap
1. **Phase 1 (Month 1):** Prototype testing in controlled greenhouse environment (Current Status).
2. **Phase 2 (Month 3):** Mesh network implementation for multi-node coverage.
3. **Phase 3 (Month 6):** Solar-power integration and enclosure IP67 certification.

---

# Final Technical Report Summary

### System Overview
The system integrates a Seeed Studio XIAO ESP32-S3 running an Arduino-ESP32 framework. It manages environmental data via a DHT22 and Soil sensor.

### Intelligence Layer
Edge intelligence was added via a **5-point Rolling Average** filter to smooth noisy soil readings, preventing "jitter" in pump actuation. A **Rule-based Classifier** categorizes the environment into four distinct states, allowing for nuanced telemetry.

### Connectivity Data
The transition from **REST to MQTT** reduced bandwidth overhead by **85%**. Real-world testing confirmed a self-healing time of **~9 seconds** during simulated WiFi dropouts.

### Security Compliance
The system passed fault injection tests and implements a shared-token command architecture to prevent unauthorized actuation.