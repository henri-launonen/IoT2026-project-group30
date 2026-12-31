# Generated Cmake Pico project file

cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Initialise pico_sdk from installed location
# (note this can come from environment, CMake cache etc)

# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.1)
set(toolchainVersion 15_2_Rel1)
set(picotoolVersion 2.3.1)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
set(PICO_BOARD pico_w CACHE STRING "Board type")

# Pull in Raspberry Pi Pico SDK (must be before project)
include(pico_sdk_import.cmake)

project(IoT2026 C CXX ASM)

# Initialise the Raspberry Pi Pico SDK
pico_sdk_init()


# Import AM2302 driver
add_subdirectory(external/pico_dht/dht)

# Add executable. Default name is the project name, version 0.1

add_executable(IoT2026 main.cpp benchmark.cpp mqtt.cpp measure.cpp utils.cpp)

pico_set_program_name(IoT2026 "IoT2026")
pico_set_program_version(IoT2026 "0.1")

# Modify the below lines to enable/disable output over UART/USB
pico_enable_stdio_uart(IoT2026 0)
pico_enable_stdio_usb(IoT2026 1)

# Start Wi-Fi and MQTT even when no serial monitor is attached.
target_compile_definitions(IoT2026 PRIVATE
MQTT_OUTPUT_RINGBUF_SIZE=2048
MQTT_REQ_MAX_IN_FLIGHT=16
MEM_SIZE=24000
)

# Add the standard library to the build
target_link_libraries(IoT2026
        pico_stdlib
        hardware_timer
        hardware_watchdog
        hardware_clocks
        pico_cyw43_arch_lwip_threadsafe_background
        pico_unique_id
        pico_lwip_mqtt
        pico_lwip_mbedtls
        pico_lwip_sntp
        pico_mbedtls
        dht
        )

# Add the standard include files to the build
target_include_directories(IoT2026 PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}
)

# Add any user requested libraries
target_link_libraries(IoT2026 
        hardware_timer
        hardware_watchdog
        hardware_clocks
        pico_cyw43_arch_lwip_threadsafe_background
        pico_unique_id
        pico_lwip_mqtt
        pico_lwip_mbedtls
        pico_lwip_sntp
        pico_mbedtls
        )

pico_add_extra_outputs(IoT2026)

target_compile_definitions(IoT2026 PRIVATE
    ALTCP_MBEDTLS_AUTHMODE=MBEDTLS_SSL_VERIFY_REQUIRED
)
