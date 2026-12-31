cmake_minimum_required(VERSION 3.13)

# Board: original Raspberry Pi Pico / Pico H (RP2040)
set(PICO_BOARD pico CACHE STRING "Board type")

include(pico_sdk_import.cmake)

file(STRINGS "${CMAKE_CURRENT_LIST_DIR}/VERSION" FW_VERSION LIMIT_COUNT 1)
string(STRIP "${FW_VERSION}" FW_VERSION)
string(REPLACE "." ";" FW_VERSION_LIST "${FW_VERSION}")
list(GET FW_VERSION_LIST 0 FW_VERSION_MAJOR)
list(GET FW_VERSION_LIST 1 FW_VERSION_MINOR)
list(GET FW_VERSION_LIST 2 FW_VERSION_PATCH)

project(rdc_controller C CXX ASM)
set(CMAKE_C_STANDARD 11)

pico_sdk_init()

add_executable(rdc_controller
    src/main.c
    src/usb_descriptors.c
    src/keys.c
)

target_include_directories(rdc_controller PRIVATE ${CMAKE_CURRENT_LIST_DIR}/src)

target_compile_definitions(rdc_controller PRIVATE
    FW_VERSION="${FW_VERSION}"
    FW_VERSION_MAJOR=${FW_VERSION_MAJOR}
    FW_VERSION_MINOR=${FW_VERSION_MINOR}
    FW_VERSION_PATCH=${FW_VERSION_PATCH}
)

target_compile_options(rdc_controller PRIVATE -Wall -Wextra -Wno-unused-parameter)

target_link_libraries(rdc_controller PRIVATE
    pico_stdlib
    pico_unique_id
    pico_bootrom
    hardware_watchdog
    tinyusb_device
)

# USB is driven by our own TinyUSB descriptors (keyboard + serial), not stdio.
pico_enable_stdio_usb(rdc_controller 0)
pico_enable_stdio_uart(rdc_controller 0)

pico_set_program_name(rdc_controller "RaspberryDanceCube Controller")
pico_set_program_version(rdc_controller "${FW_VERSION}")

set_target_properties(rdc_controller PROPERTIES OUTPUT_NAME "rdc-controller-${FW_VERSION}")
pico_add_extra_outputs(rdc_controller)
