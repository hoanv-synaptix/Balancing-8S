idf_component_register(SRCS "gateway_wifi.c"
                       INCLUDE_DIRS "include"
                       REQUIRES gateway_storage ota_cloud esp_wifi esp_netif esp_event lwip log sys_config)
