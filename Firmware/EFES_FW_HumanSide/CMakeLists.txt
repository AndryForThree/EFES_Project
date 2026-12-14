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
set(CMAKE_PROJECT_NAME EFES_FW_HumanSide)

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

set_target_properties(${CMAKE_PROJECT_NAME} STM32_Drivers PROPERTIES
    INTERPROCEDURAL_OPTIMIZATION TRUE
)

# Link directories setup
target_link_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined library search paths
)

# Add sources to executable
set(EFES_PWM_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../customLibs/PWM")
set(EFES_ADC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../customLibs/ADC")
set(EFES_DAC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../customLibs/DAC")
set(EFES_CAN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../customLibs/CAN")
set(CAN_PROTOCOL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../CAN_Protocol")
set(EFES_DISPLAY_SOURCES
    customLibs/ST7789/st7789.c
    customLibs/ST7789/st7789_graphics.c
    customLibs/ST7789/st7789_transport.c
    customLibs/ST7789/Fonts/fonts_generated.c
    customLibs/ST7789/Assets/assets_generated.c
    customLibs/BANNER/Banner.c
    customLibs/UI/UI_module.c
    customLibs/UI/UI_items.c
    customLibs/UI/UI_page_home/UI_home.c
    customLibs/UI/UI_page_sensor/UI_sensor.c
    customLibs/UI/UI_page_steering/UI_steering.c
    customLibs/UI/UI_page_can/UI_can.c
    customLibs/UI/UI_page_settings/UI_settings.c
)
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user sources here
	customLibs/App/App.c
	customLibs/BUTTON/button.c
	customLibs/SPEAKER/music.c
	customLibs/SPEAKER/music_sounds.c
	customLibs/LEDS/LEDS.c
	customLibs/LED_HumanSide/LED_HumanSide.c
	"${EFES_PWM_DIR}/PWM.c"
	"${EFES_ADC_DIR}/ADC.c"
	"${EFES_DAC_DIR}/DAC.c"
	"${EFES_CAN_DIR}/CAN.c"
	"${CAN_PROTOCOL_DIR}/CAN_Protocol.c"
	customLibs/FLASH/W25Q32_flash.c
	customLibs/FLASH/FlashAssetManager.c
	customLibs/FLASH/FlashRingManager.c
	customLibs/FLASH/FlashAccess.c
	customLibs/SPI/SPI-Master.c
	customLibs/SteeringSensor/SteeringSensor.c
	customLibs/b2ac/EllipseFit.c
	customLibs/b2ac/EllipseFit_double.c
	customLibs/b2ac/Eigenmethods_double.c
	customLibs/StackDebug/stack_debug.c
    ${EFES_DISPLAY_SOURCES}
)

# Keep Debug optimization here: CubeMX regenerates the toolchain file.
# Target options follow the toolchain flags, so -Os overrides its -O0.
target_compile_options(${CMAKE_PROJECT_NAME} PRIVATE
    $<$<CONFIG:Debug>:-Os>
    $<$<CONFIG:Release>:-g>
)

target_link_options(${CMAKE_PROJECT_NAME} PRIVATE
    "LINKER:--undefined=StackDebug_GetPeakBytes"
)

# Optimize display and UI code for size in Debug
set_property(SOURCE ${EFES_DISPLAY_SOURCES} APPEND PROPERTY COMPILE_OPTIONS
    $<$<CONFIG:Debug>:-Os>
)

# Keep the HAL compact enough for 128 KiB of flash in Debug builds.
target_compile_options(STM32_Drivers PRIVATE
    $<$<CONFIG:Debug>:-Os>
)

# Add include paths
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined include paths
    customLibs/ST7789
    customLibs/BANNER
    customLibs/UI
	customLibs/UI/UI_page_home
	customLibs/UI/UI_page_sensor
	customLibs/UI/UI_page_steering
	customLibs/UI/UI_page_can
	customLibs/UI/UI_page_settings
	customLibs/App
	customLibs/BUTTON
	customLibs/SPEAKER
	customLibs/LEDS
	customLibs/LED_HumanSide
	"${EFES_PWM_DIR}"
	"${EFES_ADC_DIR}"
	"${EFES_DAC_DIR}"
	"${EFES_CAN_DIR}"
	"${CAN_PROTOCOL_DIR}"
	customLibs/FLASH
	customLibs/ST7789/Assets
	customLibs/SPI
	customLibs/SteeringSensor
	customLibs/b2ac
)

# Add project symbols (macros)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined symbols
)

# Remove wrong libob.a library dependency when using cpp files
list(REMOVE_ITEM CMAKE_C_IMPLICIT_LINK_LIBRARIES ob)

# Add linked libraries
target_link_libraries(${CMAKE_PROJECT_NAME}
    stm32cubemx
    m

    # Add user defined libraries
)

add_subdirectory(FlashLoader)
