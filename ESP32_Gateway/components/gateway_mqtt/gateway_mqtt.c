#include "gateway_mqtt.h"
#include "sys_config.h"
#include "ota_cloud.h"
#include "mqtt_client.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "gateway_mqtt";
static esp_mqtt_client_handle_t s_client = NULL;

static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data) {
    esp_mqtt_event_handle_t event = event_data;
    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            ESP_LOGI(TAG, "MQTT Connected to %s", CONFIG_MQTT_BROKER_URL);
            esp_mqtt_client_subscribe(s_client, CONFIG_MQTT_CMD_TOPIC, 0);
            ESP_LOGI(TAG, "Subscribed to %s", CONFIG_MQTT_CMD_TOPIC);
            esp_mqtt_client_publish(s_client, CONFIG_MQTT_STATUS_TOPIC, "Gateway MQTT Online", 0, 0, 0);
            break;
            
        case MQTT_EVENT_DISCONNECTED:
            ESP_LOGW(TAG, "MQTT Disconnected");
            break;
            
        case MQTT_EVENT_DATA:
            ESP_LOGI(TAG, "MQTT Data received on topic: %.*s", event->topic_len, event->topic);
            ESP_LOGI(TAG, "Payload: %.*s", event->data_len, event->data);
            
            // Check if topic matches
            if (strncmp(event->topic, CONFIG_MQTT_CMD_TOPIC, event->topic_len) == 0) {
                if (strncmp(event->data, CONFIG_MQTT_CMD_UPDATE_PAYLOAD, strlen(CONFIG_MQTT_CMD_UPDATE_PAYLOAD)) == 0) {
                    ESP_LOGI(TAG, "Received OTA Update command via MQTT! Triggering check_now...");
                    esp_mqtt_client_publish(s_client, CONFIG_MQTT_STATUS_TOPIC, "Triggering OTA Check...", 0, 0, 0);
                    // Trigger an immediate OTA check, force=true to bypass cooldowns if necessary
                    ota_cloud_check_now(NULL, true);
                }
            }
            break;
            
        case MQTT_EVENT_ERROR:
            ESP_LOGE(TAG, "MQTT Error");
            break;
            
        default:
            break;
    }
}

static void mqtt_ota_monitor_task(void *pvParameters) {
    ota_status_t status;
    ota_state_t last_state = OTA_STATE_IDLE;
    
    while (1) {
        if (s_client != NULL && ota_cloud_get_status(&status) == ESP_OK) {
            if (last_state != status.state) {
                const char *msg = NULL;
                char buf[256];
                
                if (status.state == OTA_STATE_SUCCESS) {
                    msg = "OTA Update SUCCESS! STM32 is running new firmware.";
                } else if (status.state == OTA_STATE_FAILED) {
                    snprintf(buf, sizeof(buf), "OTA Update FAILED! Error: %s", status.last_error);
                    msg = buf;
                } else if (status.state == OTA_STATE_DOWNLOADING_BIN) {
                    msg = "OTA Downloading firmware from Github...";
                } else if (status.state == OTA_STATE_FLASHING) {
                    msg = "OTA Flashing STM32 via YMODEM...";
                } else if (status.state == OTA_STATE_IDLE && last_state == OTA_STATE_CHECKING) {
                    msg = "OTA Check finished. Firmware is already up to date.";
                }
                
                if (msg) {
                    ESP_LOGI(TAG, "Publishing Status: %s", msg);
                    esp_mqtt_client_publish(s_client, CONFIG_MQTT_STATUS_TOPIC, msg, 0, 1, 0);
                }
                
                last_state = status.state;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

esp_err_t gateway_mqtt_init(void) {
    ESP_LOGI(TAG, "Initializing MQTT Client...");
    
    esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = CONFIG_MQTT_BROKER_URL,
    };

    s_client = esp_mqtt_client_init(&mqtt_cfg);
    if (!s_client) {
        ESP_LOGE(TAG, "Failed to initialize MQTT client");
        return ESP_FAIL;
    }

    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    esp_mqtt_client_start(s_client);
    
    xTaskCreate(mqtt_ota_monitor_task, "mqtt_ota_monitor", 4096, NULL, 5, NULL);
    
    return ESP_OK;
}
