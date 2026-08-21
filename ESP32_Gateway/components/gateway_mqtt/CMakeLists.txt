idf_component_register(SRCS "gateway_mqtt.c"
                    INCLUDE_DIRS "include"
                    REQUIRES mqtt ota_cloud sys_config json bms_serial_master)
