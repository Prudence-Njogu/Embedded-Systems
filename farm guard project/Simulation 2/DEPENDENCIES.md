# FarmGuard Project Dependencies

## 1. Local Environment
- **Node.js**: v20.x (LTS) - Required for Node-RED.
- **NPM**: v10.x - Required for managing Node-RED palettes.

## 2. Node-RED Palette Nodes
To run `flows (1).json`, install the following:
- `@flowfuse/node-red-dashboard` (For the UI)
- `node-red-contrib-mqtt-broker` (If running a local broker)

## 3. Firmware (PlatformIO)
- **Framework**: Arduino / ESP32-S3
- **Libraries**: DHT Sensor, Adafruit SSD1306, ArduinoJson 7, PubSubClient.