# The loader runs in SRAM instead of using the HumanSide application linker script
set(CMAKE_EXE_LINKER_FLAGS "")

set(firmware_dir "${CMAKE_CURRENT_SOURCE_DIR}/..")
set(package "${firmware_dir}/../ExternalFlash/assets.bin")
set(package_bytes 0)
if(EXISTS "${package}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${package}")
    file(SIZE "${package}" package_bytes)
endif()

add_executable(EFES_FlashLoader EXCLUDE_FROM_ALL
    loader.c
    "${firmware_dir}/Core/Src/main.c"
    "${firmware_dir}/Core/Src/gpio.c"
    "${firmware_dir}/Core/Src/dma.c"
    "${firmware_dir}/Core/Src/spi.c"
    "${firmware_dir}/Core/Src/tim.c"
    "${firmware_dir}/Core/Src/stm32g4xx_it.c"
    "${firmware_dir}/Core/Src/stm32g4xx_hal_msp.c"
    "${firmware_dir}/customLibs/FLASH/W25Q32_flash.c"
    "${firmware_dir}/customLibs/SPI/SPI-Master.c"
    "${firmware_dir}/customLibs/LEDS/LEDS.c"
    "${firmware_dir}/customLibs/LED_HumanSide/LED_HumanSide.c"
    "${firmware_dir}/customLibs/ST7789/st7789_transport.c"
    "${firmware_dir}/../customLibs/PWM/PWM.c"
)
set_target_properties(EFES_FlashLoader PROPERTIES SUFFIX ".stldr")
get_target_property(humanside_includes ${CMAKE_PROJECT_NAME} INCLUDE_DIRECTORIES)
target_include_directories(EFES_FlashLoader PRIVATE ${humanside_includes})
target_compile_definitions(EFES_FlashLoader PRIVATE
    ASSET_PACKAGE_BYTES=${package_bytes}
    W25Q32_FLASH_MAX_SCK_KHZ=20000
)
target_compile_options(EFES_FlashLoader PRIVATE -Os)
target_link_libraries(EFES_FlashLoader PRIVATE STM32_Drivers)
target_link_options(EFES_FlashLoader PRIVATE -nostartfiles --specs=nano.specs
    "-T${CMAKE_CURRENT_SOURCE_DIR}/loader.ld"
    "-Wl,--gc-sections,-Map=${CMAKE_CURRENT_BINARY_DIR}/EFES_FlashLoader.map"
)
set_property(TARGET EFES_FlashLoader APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/loader.ld")
