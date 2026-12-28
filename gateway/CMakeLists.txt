# GlacioGuard-Bolivia Gateway — build CMake independiente de CubeMX
cmake_minimum_required(VERSION 3.22)

if(NOT CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE ${CMAKE_CURRENT_SOURCE_DIR}/cmake/gcc-arm-none-eabi.cmake)
endif()
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug)
endif()

project(glacioguard_gateway C ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(HAL_DIR  ${CMAKE_SOURCE_DIR}/Drivers/STM32G4xx_HAL_Driver)
set(DEV_DIR  ${CMAKE_SOURCE_DIR}/Drivers/CMSIS_Device_G4)
set(CORE_DIR ${CMAKE_SOURCE_DIR}/Drivers/CMSIS_Core/CMSIS/Core)
set(FF_DIR   ${CMAKE_SOURCE_DIR}/Middlewares/FatFs/source)

# ---- Aplicación ----
file(GLOB APP_SOURCES ${CMAKE_SOURCE_DIR}/Core/Src/*.c)

# ---- HAL (solo los módulos usados) ----
set(HAL_MODULES
    stm32g4xx_hal stm32g4xx_hal_cortex stm32g4xx_hal_dma stm32g4xx_hal_dma_ex
    stm32g4xx_hal_exti stm32g4xx_hal_flash stm32g4xx_hal_flash_ex stm32g4xx_hal_gpio
    stm32g4xx_hal_i2c stm32g4xx_hal_i2c_ex stm32g4xx_hal_iwdg stm32g4xx_hal_pwr
    stm32g4xx_hal_pwr_ex stm32g4xx_hal_rcc stm32g4xx_hal_rcc_ex stm32g4xx_hal_spi
    stm32g4xx_hal_spi_ex stm32g4xx_hal_uart stm32g4xx_hal_uart_ex)
list(TRANSFORM HAL_MODULES PREPEND ${HAL_DIR}/Src/)
list(TRANSFORM HAL_MODULES APPEND .c)

add_executable(${PROJECT_NAME}
    ${APP_SOURCES}
    ${HAL_MODULES}
    ${DEV_DIR}/Source/Templates/system_stm32g4xx.c
    ${DEV_DIR}/Source/Templates/gcc/startup_stm32g431xx.s
    ${FF_DIR}/ff.c
    ${CMAKE_SOURCE_DIR}/FATFS/sd_diskio.c
)

target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMAKE_SOURCE_DIR}/Core/Inc
    ${CMAKE_SOURCE_DIR}/FATFS          # ffconf.h
    ${FF_DIR}
    ${HAL_DIR}/Inc
    ${DEV_DIR}/Include
    ${CORE_DIR}/Include
)

target_compile_definitions(${PROJECT_NAME} PRIVATE
    STM32G431xx
    USE_HAL_DRIVER
    $<$<CONFIG:Debug>:DEBUG>
)

# Avisos de código de terceros (HAL/FatFs) no son nuestros.
set_source_files_properties(${HAL_MODULES} ${FF_DIR}/ff.c
    PROPERTIES COMPILE_OPTIONS "-Wno-unused-parameter;-Wno-sign-compare")

target_link_options(${PROJECT_NAME} PRIVATE
    -T${CMAKE_SOURCE_DIR}/STM32G431KBUX_FLASH.ld
    -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard
    --specs=nano.specs
    -u _printf_float                     # %f en snprintf (CSV, OLED, UART)
    -Wl,--gc-sections
    -Wl,-Map=${PROJECT_NAME}.map,--cref
    -Wl,--print-memory-usage
    -Wl,--no-warn-rwx-segments
)
target_link_libraries(${PROJECT_NAME} PRIVATE m)

add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex   $<TARGET_FILE:${PROJECT_NAME}> ${PROJECT_NAME}.hex
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${PROJECT_NAME}> ${PROJECT_NAME}.bin
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:${PROJECT_NAME}>
    COMMENT "Generando .hex/.bin")
