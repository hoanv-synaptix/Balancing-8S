idf_component_register(SRCS "gateway_app.c"
                       INCLUDE_DIRS "include"
                       REQUIRES gateway_storage gateway_wifi gateway_web ota_cloud stm32_ota gateway_mqtt bms_serial_master)

