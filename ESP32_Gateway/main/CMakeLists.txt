idf_component_register(SRCS "main.c" "mongoose.c" "ota_cloud.c"
                       INCLUDE_DIRS "."
                       REQUIRES nvs_flash esp_wifi esp_netif esp_event vfs lwip esp_timer app_update driver spiffs stm32_ota esp_http_client mbedtls)

