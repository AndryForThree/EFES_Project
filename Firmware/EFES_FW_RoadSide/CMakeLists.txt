cmake_minimum_required(VERSION 3.22)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

set(CMAKE_PROJECT_NAME EFES_FW_RoadSide)
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)
project(${CMAKE_PROJECT_NAME} LANGUAGES C ASM)

add_executable(${CMAKE_PROJECT_NAME})
add_subdirectory(cmake/stm32cubemx)

set(EFES_ADC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../customLibs/ADC")
set(EFES_PWM_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../customLibs/PWM")
target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    "${EFES_ADC_DIR}/ADC.c"
	"${EFES_PWM_DIR}/PWM.c"
    customLibs/DRV8874/DRV8874.c
)
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    "${EFES_ADC_DIR}"
	"${EFES_PWM_DIR}"
    customLibs/DRV8874
)

list(REMOVE_ITEM CMAKE_C_IMPLICIT_LINK_LIBRARIES ob)
target_link_libraries(${CMAKE_PROJECT_NAME} stm32cubemx)
