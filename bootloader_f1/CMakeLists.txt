cmake_minimum_required(VERSION 3.22)

if(NOT CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_LIST_DIR}/../cmake/arm-none-eabi-gcc.cmake" CACHE FILEPATH "STM32 Arm GCC toolchain")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

project(BmsBootloader C ASM)

include(${CMAKE_CURRENT_LIST_DIR}/../cmake/stm32f103_common.cmake)

set(BMS_BOOT_CUBEMX_DIR "${CMAKE_CURRENT_LIST_DIR}/Bootloader")
set(BMS_BOOT_LINKER_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/STM32F103CBTX_BOOT.ld")

bms_add_stm32f103_target(bms_bootloader
    "${BMS_BOOT_CUBEMX_DIR}"
    "${BMS_BOOT_LINKER_SCRIPT}"
    "${BMS_STM32_BOOT_MAX_BYTES}"
    "${CMAKE_CURRENT_LIST_DIR}/Core/Src/boot_jump.c"
    "${CMAKE_CURRENT_LIST_DIR}/Core/Src/boot_safety.c"
    "${CMAKE_CURRENT_LIST_DIR}/Core/Src/boot_uart_proto.c"
    "${CMAKE_CURRENT_LIST_DIR}/../shared/src/bms_boot_metadata.c"
    "${CMAKE_CURRENT_LIST_DIR}/../shared/src/bms_crc32.c"
    "${CMAKE_CURRENT_LIST_DIR}/../shared/src/bms_image_header.c"
)

target_include_directories(bms_bootloader PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/Core/Inc"
    "${CMAKE_CURRENT_LIST_DIR}/../shared/include"
)

bms_require_balancer_labels("${BMS_BOOT_CUBEMX_DIR}/Core/Inc/main.h" "Bootloader")
bms_require_any_hal_module("${BMS_BOOT_CUBEMX_DIR}/Core/Inc/stm32f1xx_hal_conf.h" "Bootloader" HAL_UART_MODULE_ENABLED HAL_USART_MODULE_ENABLED)
bms_require_hal_module("${BMS_BOOT_CUBEMX_DIR}/Core/Inc/stm32f1xx_hal_conf.h" "Bootloader" HAL_CRC_MODULE_ENABLED)
bms_require_hal_module("${BMS_BOOT_CUBEMX_DIR}/Core/Inc/stm32f1xx_hal_conf.h" "Bootloader" HAL_IWDG_MODULE_ENABLED)
bms_require_generated_source("${BMS_BOOT_CUBEMX_DIR}" "Core/Src/usart.c" "Bootloader" "ESP32 OTA UART source")
bms_require_generated_source("${BMS_BOOT_CUBEMX_DIR}" "Core/Src/crc.c" "Bootloader" "CRC source")
bms_require_generated_source("${BMS_BOOT_CUBEMX_DIR}" "Core/Src/iwdg.c" "Bootloader" "IWDG source")
bms_require_any_hal_driver("${BMS_BOOT_CUBEMX_DIR}" "Bootloader" uart usart)
bms_require_hal_driver("${BMS_BOOT_CUBEMX_DIR}" "Bootloader" crc)
bms_require_hal_driver("${BMS_BOOT_CUBEMX_DIR}" "Bootloader" iwdg)
