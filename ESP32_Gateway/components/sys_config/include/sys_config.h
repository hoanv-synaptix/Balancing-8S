#pragma once

// ==========================================
// WIFI CONFIGURATION
// ==========================================
// Default Setup AP SSID
#define CONFIG_WIFI_AP_SSID       "BMS_Setup_Wifi"
// Default Setup AP Password (leave empty for open network)
#define CONFIG_WIFI_AP_PASSWORD   "bmssetup123"
// Default AP Channel
#define CONFIG_WIFI_AP_CHANNEL    1
// Maximum concurrent connections to Setup AP
#define CONFIG_WIFI_MAX_CONN      1


// ==========================================
// CLOUD OTA CONFIGURATION
// ==========================================
// Hardcoded Manifest URL for production
#define CONFIG_OTA_MANIFEST_URL   "https://raw.githubusercontent.com/hoanv-synaptix/OTA/refs/heads/main/manifest.json"
// Default Check Interval in seconds
#define CONFIG_OTA_CHECK_INTERVAL 3600

// ==========================================
// MQTT CONFIGURATION
// ==========================================
#define CONFIG_MQTT_BROKER_URL    "mqtt://broker.hivemq.com"
#define CONFIG_MQTT_CMD_TOPIC     "bambo_bms/gateway/ota/cmd"
#define CONFIG_MQTT_STATUS_TOPIC  "bambo_bms/gateway/ota/status"
#define CONFIG_MQTT_CMD_UPDATE_PAYLOAD "1"

#define TOPIC_TELEMETRY_REQ "bambo_bms/gateway/telemetry/req"
#define TOPIC_TELEMETRY_RES "bambo_bms/gateway/telemetry/res"
#define TOPIC_CONFIG_REQ    "bambo_bms/gateway/config/req"
#define TOPIC_CONFIG_RES    "bambo_bms/gateway/config/res"
#define TOPIC_CONFIG_SET    "bambo_bms/gateway/config/set"
