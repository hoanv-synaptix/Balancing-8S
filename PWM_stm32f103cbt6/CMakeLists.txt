cmake_minimum_required(VERSION 3.22)

#
# This file is generated only once,
# and is not re-generated if converter is called multiple times.
#
# User is free to modify the file as much as necessary
#

# Setup compiler settings
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)


# Define the build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

# Set the project name
set(CMAKE_PROJECT_NAME PWM_stm32f103cbt6)

# Enable compile command to ease indexing with e.g. clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

# Core project settings
project(${CMAKE_PROJECT_NAME})
message("Build type: " ${CMAKE_BUILD_TYPE})

# Enable CMake support for ASM and C languages
enable_language(C ASM)

# Create an executable object type
add_executable(${CMAKE_PROJECT_NAME})

# Add STM32CubeMX generated sources
add_subdirectory(cmake/stm32cubemx)

# Link directories setup
target_link_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined library search paths
)

file(GLOB_RECURSE USER_SOURCES CONFIGURE_DEPENDS
    "apps/*.c"
    "services/*.c"
    "drivers/*.c"
    "platform/*.c"
)
list(FILTER USER_SOURCES EXCLUDE REGEX "[Dd]rivers/STM32F1xx_HAL_Driver")
list(FILTER USER_SOURCES EXCLUDE REGEX "[Dd]rivers/CMSIS")
list(FILTER USER_SOURCES EXCLUDE REGEX "platform/board/spi_msp\\.c$")
# Exclude CLI, tests, and old OTA client to save space for OTA
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    list(FILTER USER_SOURCES EXCLUDE REGEX "apps/system/blc_uart_control\\.c$")
    list(FILTER USER_SOURCES EXCLUDE REGEX "apps/system/stm32_ota_client\\.c$")
    list(FILTER USER_SOURCES EXCLUDE REGEX "apps/system/blc_test\\.c$")
    list(FILTER USER_SOURCES EXCLUDE REGEX "apps/system/factory_test\\.c$")
endif()
# CubeMX owns HAL SPI MSP hooks in Core/Src/stm32f1xx_hal_msp.c.
list(FILTER USER_SOURCES EXCLUDE REGEX "platform/board/spi_msp\\.c$")

# Add sources to executable
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    ${USER_SOURCES}
)

# Add include paths
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    apps/system
    apps/balancing
    apps/fct
    apps/engineering
    services/measurement
    services/energy_transfer
    services/blc_routing
    services/safety
    services/communication
    services/logging
    services/diagnostics
    services/configuration
    drivers/adc
    drivers/pwm
    drivers/hc595
    drivers/ntc_mux
    drivers/flash
    drivers/uart
    drivers/rs485
    drivers/relay
    drivers/board_io
    platform/stm32f1xx_hal
    platform/startup
    platform/linker
    platform/board
)

# Add project symbols (macros)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    USER_VECT_TAB_ADDRESS
)

# Remove wrong libob.a library dependency when using cpp files
list(REMOVE_ITEM CMAKE_C_IMPLICIT_LINK_LIBRARIES ob)

# Add linked libraries
target_link_libraries(${CMAKE_PROJECT_NAME}
    stm32cubemx

    # Add user defined libraries
)

# Generate .bin file
add_custom_command(TARGET ${CMAKE_PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${CMAKE_PROJECT_NAME}> ${CMAKE_PROJECT_NAME}.bin
)
