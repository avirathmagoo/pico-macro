if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.0)
set(toolchainVersion 15_2_Rel1)
set(picotoolVersion 2.3.0)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(PICO_BOARD pico CACHE STRING "Board type")

include(pico_sdk_import.cmake)

project(macropad_firmware C CXX ASM)

pico_sdk_init()

add_executable(macropad_firmware
    main.c
    usb_descriptors.c
    ssd1306.c
)

target_include_directories(macropad_firmware PRIVATE ${CMAKE_CURRENT_LIST_DIR})

pico_enable_stdio_uart(macropad_firmware 1)
pico_enable_stdio_usb(macropad_firmware 0)

target_link_libraries(macropad_firmware PRIVATE
    pico_stdlib
    hardware_i2c
    hardware_irq
    tinyusb_device
    tinyusb_board
)

pico_add_extra_outputs(macropad_firmware)
