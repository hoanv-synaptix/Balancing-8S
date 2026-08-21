#include "gateway_mqtt.h"
#include "sys_config.h"
#include "ota_cloud.h"
#include "mqtt_client.h"
#include "esp_log.h"
#include <string.h>
#include "cJSON.h"
#include "bms_serial_master.h"

static const char *TAG = "gateway_mqtt";
static esp_mqtt_client_handle_t s_client = NULL;

static void process_mqtt_data(esp_mqtt_event_handle_t event) {
    char topic[128];
    char data[256];
    
    snprintf(topic, sizeof(topic), "%.*s", event->topic_len, event->topic);
    snprintf(data, sizeof(data), "%.*s", event->data_len, event->data);
    
    // 1. Lệnh OTA
    if (strcmp(topic, CONFIG_MQTT_CMD_TOPIC) == 0) {
        if (strncmp(data, CONFIG_MQTT_CMD_UPDATE_PAYLOAD, strlen(CONFIG_MQTT_CMD_UPDATE_PAYLOAD)) == 0) {
            ESP_LOGI(TAG, "Triggering OTA Check...");
            esp_mqtt_client_publish(s_client, CONFIG_MQTT_STATUS_TOPIC, "Triggering OTA Check...", 0, 0, 0);
            ota_cloud_check_now(NULL, true);
        }
    }
    // 2. Yêu cầu Telemetry
    else if (strcmp(topic, TOPIC_TELEMETRY_REQ) == 0) {
        cJSON *res = cJSON_CreateObject();
        if (strncmp(data, "VOL", 3) == 0) {
            bms_voltages_t vol;
            if (bms_master_req_voltages(&vol) == ESP_OK) {
                cJSON_AddStringToObject(res, "type", "VOL");
                cJSON_AddNumberToObject(res, "pack_mv", vol.pack_mv);
                int cells_mv_int[8];
                for(int i=0; i<8; i++) cells_mv_int[i] = vol.cells_mv[i];
                cJSON *arr = cJSON_CreateIntArray(cells_mv_int, 8);
                cJSON_AddItemToObject(res, "cells_mv", arr);
            }
        } else if (strncmp(data, "TEMP", 4) == 0) {
            bms_temps_t temp;
            if (bms_master_req_temps(&temp) == ESP_OK) {
                cJSON_AddStringToObject(res, "type", "TEMP");
                cJSON_AddNumberToObject(res, "board_c", temp.board_x10 / 10.0);
                int cells_c[8];
                for(int i=0; i<8; i++) cells_c[i] = temp.cells_x10[i] / 10;
                cJSON *arr = cJSON_CreateIntArray(cells_c, 8);
                cJSON_AddItemToObject(res, "cells_c", arr);
            }
        } else if (strncmp(data, "IR", 2) == 0) {
            bms_ir_t ir;
            if (bms_master_req_ir(&ir) == ESP_OK) {
                cJSON_AddStringToObject(res, "type", "IR");
                int cells_ir_int[8];
                for(int i=0; i<8; i++) cells_ir_int[i] = ir.cells_mohm[i];
                cJSON *arr = cJSON_CreateIntArray(cells_ir_int, 8);
                cJSON_AddItemToObject(res, "cells_mohm", arr);
            }
        } else if (strncmp(data, "STATUS", 6) == 0) {
            bms_status_t st;
            if (bms_master_req_status(&st) == ESP_OK) {
                cJSON_AddStringToObject(res, "type", "STATUS");
                cJSON_AddNumberToObject(res, "state", st.state);
                cJSON_AddNumberToObject(res, "cell_id", st.cell_id);
                cJSON_AddNumberToObject(res, "dcdc_i_ma", st.dcdc_i_ma);
                cJSON_AddNumberToObject(res, "dcdc_v_mv", st.dcdc_v_mv);
            }
        }
        
        char *str = cJSON_PrintUnformatted(res);
        if (str) {
            esp_mqtt_client_publish(s_client, TOPIC_TELEMETRY_RES, str, 0, 0, 0);
            free(str);
        }
        cJSON_Delete(res);
    }
    // 3. Yêu cầu Lấy Config
    else if (strcmp(topic, TOPIC_CONFIG_REQ) == 0) {
        if (strncmp(data, "GET", 3) == 0) {
            bms_config_t cfg;
            if (bms_master_req_config(&cfg) == ESP_OK) {
                cJSON *res = cJSON_CreateObject();
                cJSON_AddStringToObject(res, "type", "CONFIG");
                cJSON_AddNumberToObject(res, "delta_cv", cfg.delta_cv);
                cJSON_AddNumberToObject(res, "current_ca", cfg.current_ca);
                cJSON_AddNumberToObject(res, "overtemp_c", cfg.overtemp_c);
                cJSON_AddNumberToObject(res, "balance_ms", cfg.balance_ms);
                cJSON_AddNumberToObject(res, "relax_ms", cfg.relax_ms);
                cJSON_AddNumberToObject(res, "vset_mv", cfg.vset_mv);
                cJSON_AddNumberToObject(res, "ovp_mv", cfg.ovp_mv);
                cJSON_AddNumberToObject(res, "ocp_ma", cfg.ocp_ma);
                
                char *str = cJSON_PrintUnformatted(res);
                if (str) {
                    esp_mqtt_client_publish(s_client, TOPIC_CONFIG_RES, str, 0, 0, 0);
                    free(str);
                }
                cJSON_Delete(res);
            }
        }
    }
    // 4. Set Config
    else if (strcmp(topic, TOPIC_CONFIG_SET) == 0) {
        cJSON *req = cJSON_Parse(data);
        if (req) {
            bms_config_t cfg = {0};
            // Cần GET cấu hình hiện tại để đắp vào các trường thiếu (do SET_CONFIG 0x20 đòi đủ)
            if (bms_master_req_config(&cfg) == ESP_OK) {
                cJSON *item = cJSON_GetObjectItem(req, "delta_cv");
                if (item) cfg.delta_cv = item->valueint;
                item = cJSON_GetObjectItem(req, "current_ca");
                if (item) cfg.current_ca = item->valueint;
                item = cJSON_GetObjectItem(req, "overtemp_c");
                if (item) cfg.overtemp_c = item->valueint;
                item = cJSON_GetObjectItem(req, "balance_ms");
                if (item) cfg.balance_ms = item->valueint;
                item = cJSON_GetObjectItem(req, "relax_ms");
                if (item) cfg.relax_ms = item->valueint;
                item = cJSON_GetObjectItem(req, "vset_mv");
                if (item) cfg.vset_mv = item->valueint;
                item = cJSON_GetObjectItem(req, "ovp_mv");
                if (item) cfg.ovp_mv = item->valueint;
                item = cJSON_GetObjectItem(req, "ocp_ma");
                if (item) cfg.ocp_ma = item->valueint;
                
                if (bms_master_set_config(&cfg) == ESP_OK) {
                    cJSON *ack = cJSON_CreateObject();
                    cJSON_AddStringToObject(ack, "type", "SET_ACK");
                    cJSON_AddStringToObject(ack, "status", "SUCCESS");
                    cJSON_AddNumberToObject(ack, "delta_cv", cfg.delta_cv);
                    cJSON_AddNumberToObject(ack, "current_ca", cfg.current_ca);
                    cJSON_AddNumberToObject(ack, "overtemp_c", cfg.overtemp_c);
                    cJSON_AddNumberToObject(ack, "balance_ms", cfg.balance_ms);
                    cJSON_AddNumberToObject(ack, "relax_ms", cfg.relax_ms);
                    cJSON_AddNumberToObject(ack, "vset_mv", cfg.vset_mv);
                    cJSON_AddNumberToObject(ack, "ovp_mv", cfg.ovp_mv);
                    cJSON_AddNumberToObject(ack, "ocp_ma", cfg.ocp_ma);
                    
                    char *str = cJSON_PrintUnformatted(ack);
                    if (str) {
                        esp_mqtt_client_publish(s_client, TOPIC_CONFIG_RES, str, 0, 0, 0);
                        free(str);
                    }
                    cJSON_Delete(ack);
                } else {
                    esp_mqtt_client_publish(s_client, TOPIC_CONFIG_RES, "{\"type\":\"SET_ACK\",\"status\":\"FAILED\"}", 0, 0, 0);
                }
            }
            cJSON_Delete(req);
        }
    }
}

static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data) {
    esp_mqtt_event_handle_t event = event_data;
    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            ESP_LOGI(TAG, "MQTT Connected to %s", CONFIG_MQTT_BROKER_URL);
            esp_mqtt_client_subscribe(s_client, CONFIG_MQTT_CMD_TOPIC, 0);
            esp_mqtt_client_subscribe(s_client, TOPIC_TELEMETRY_REQ, 0);
            esp_mqtt_client_subscribe(s_client, TOPIC_CONFIG_REQ, 0);
            esp_mqtt_client_subscribe(s_client, TOPIC_CONFIG_SET, 0);
            ESP_LOGI(TAG, "Subscribed to MQTT topics");
            esp_mqtt_client_publish(s_client, CONFIG_MQTT_STATUS_TOPIC, "Gateway MQTT Online", 0, 0, 0);
            break;
            
        case MQTT_EVENT_DISCONNECTED:
            ESP_LOGW(TAG, "MQTT Disconnected");
            break;
            
        case MQTT_EVENT_DATA:
            process_mqtt_data(event);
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
        .session.keepalive = 60,
        .network.timeout_ms = 10000,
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
