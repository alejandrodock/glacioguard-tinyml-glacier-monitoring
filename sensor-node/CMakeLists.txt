# =============================================================================
#  GlacioGuard-Bolivia :: Nodo Sensor de Campo (IEEE HART 2026 - PCB rev K)
#  MCU: STM32L432KC (NUCLEO-L432KC sin modificaciones) - STM32Cube HAL
#  Build: CMake + Ninja + GNU Tools for STM32 (extensión STM32Cube for VS Code)
# =============================================================================
cmake_minimum_required(VERSION 3.22)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

set(CMAKE_PROJECT_NAME GlacioGuard_SensorNode)

include("cmake/gcc-arm-none-eabi.cmake")

project(${CMAKE_PROJECT_NAME} C ASM)

message(STATUS "Build type: ${CMAKE_BUILD_TYPE}")

# ---------------------------- Parámetros del nodo -----------------------------
set(GG_NODE_ID          "0x0001"    CACHE STRING "Identificador LoRa del nodo (uint16)")
set(GG_SAMPLE_PERIOD_S  "21600"     CACHE STRING "Periodo de muestreo RTC en segundos (21600 = 6 h = 4 tomas/24 h)")
set(GG_LORA_FREQ_HZ     "915000000" CACHE STRING "Frecuencia LoRa en Hz (915000000..928000000)")
option(GG_DEBUG      "SWD activo en Stop 2 y breakpoint en Error_Handler" OFF)
option(GG_SERIAL_LOG "Telemetría serial USART2 115200 8N1 (enlace LoRa y modelos)" ON)

add_executable(${CMAKE_PROJECT_NAME})

set(HAL_DIR ${CMAKE_SOURCE_DIR}/Drivers/STM32L4xx_HAL_Driver)

target_sources(${CMAKE_PROJECT_NAME} PRIVATE
    # Arranque y sistema
    Core/Startup/startup_stm32l432xx.s
    Core/Src/system_stm32l4xx.c
    Core/Src/stm32l4xx_it.c
    Core/Src/syscalls.c

    # Aplicación GlacioGuard
    Core/Src/main.c
    Core/Src/system_clock.c
    Core/Src/power_manager.c
    Core/Src/adc_monitor.c
    Core/Src/ds18b20.c
    Core/Src/lora_sx1276.c
    Core/Src/tinyml_autoencoder.c

    # HAL: solo los módulos habilitados en stm32l4xx_hal_conf.h
    ${HAL_DIR}/Src/stm32l4xx_hal.c
    ${HAL_DIR}/Src/stm32l4xx_hal_adc.c
    ${HAL_DIR}/Src/stm32l4xx_hal_adc_ex.c
    ${HAL_DIR}/Src/stm32l4xx_hal_cortex.c
    ${HAL_DIR}/Src/stm32l4xx_hal_dma.c
    ${HAL_DIR}/Src/stm32l4xx_hal_dma_ex.c
    ${HAL_DIR}/Src/stm32l4xx_hal_exti.c
    ${HAL_DIR}/Src/stm32l4xx_hal_flash.c
    ${HAL_DIR}/Src/stm32l4xx_hal_flash_ex.c
    ${HAL_DIR}/Src/stm32l4xx_hal_flash_ramfunc.c
    ${HAL_DIR}/Src/stm32l4xx_hal_gpio.c
    ${HAL_DIR}/Src/stm32l4xx_hal_pwr.c
    ${HAL_DIR}/Src/stm32l4xx_hal_pwr_ex.c
    ${HAL_DIR}/Src/stm32l4xx_hal_rcc.c
    ${HAL_DIR}/Src/stm32l4xx_hal_rcc_ex.c
    ${HAL_DIR}/Src/stm32l4xx_hal_rtc.c
    ${HAL_DIR}/Src/stm32l4xx_hal_rtc_ex.c
    ${HAL_DIR}/Src/stm32l4xx_hal_spi.c
    ${HAL_DIR}/Src/stm32l4xx_hal_spi_ex.c
)

target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    Core/Inc
    ${HAL_DIR}/Inc
    Drivers/CMSIS/Device/ST/STM32L4xx/Include
    Drivers/CMSIS/Core/Include
)

target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    USE_HAL_DRIVER
    STM32L432xx
    GG_NODE_ID=${GG_NODE_ID}
    GG_SAMPLE_PERIOD_S=${GG_SAMPLE_PERIOD_S}U
    LORA_FREQUENCY_HZ=${GG_LORA_FREQ_HZ}UL
    $<$<BOOL:${GG_DEBUG}>:GG_DEBUG=1>
    $<$<BOOL:${GG_SERIAL_LOG}>:GG_SERIAL_LOG=1>
    $<$<CONFIG:Debug>:DEBUG>
)

# libm: logf() en la ecuación NTC B3950 / Steinhart-Hart (adc_monitor.c)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE m)

# El código de HAL de ST no compila limpio con -Wextra: silenciarlo solo ahí.
set_source_files_properties(
    ${HAL_DIR}/Src/stm32l4xx_hal_adc.c ${HAL_DIR}/Src/stm32l4xx_hal_rtc.c
    ${HAL_DIR}/Src/stm32l4xx_hal_rcc.c ${HAL_DIR}/Src/stm32l4xx_hal_spi.c
    ${HAL_DIR}/Src/stm32l4xx_hal_rtc_ex.c ${HAL_DIR}/Src/stm32l4xx_hal_rcc_ex.c
    PROPERTIES COMPILE_OPTIONS "-Wno-extra;-Wno-sign-compare")

# .hex / .bin y resumen de tamaño
add_custom_command(TARGET ${CMAKE_PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex   $<TARGET_FILE:${CMAKE_PROJECT_NAME}> ${CMAKE_PROJECT_NAME}.hex
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${CMAKE_PROJECT_NAME}> ${CMAKE_PROJECT_NAME}.bin
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:${CMAKE_PROJECT_NAME}>
)
