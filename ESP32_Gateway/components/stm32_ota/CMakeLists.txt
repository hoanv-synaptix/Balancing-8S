idf_component_register(SRCS "stm32_ota.c" "ymodem_sender.c"
                       INCLUDE_DIRS "include"
                       REQUIRES "driver" "esp_timer")
