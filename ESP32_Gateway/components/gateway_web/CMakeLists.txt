idf_component_register(SRCS "gateway_web.c"
                       INCLUDE_DIRS "include"
                       REQUIRES gateway_wifi gateway_storage ota_cloud stm32_ota mongoose esp_netif esp_system lwip freertos log)

