idf_component_register(SRCS "ota_cloud.c"
                       INCLUDE_DIRS "include"
                       REQUIRES mongoose stm32_ota nvs_flash spiffs esp_http_client mbedtls sys_config)
