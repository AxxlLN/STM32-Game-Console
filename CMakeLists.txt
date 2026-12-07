cmake_minimum_required(VERSION 3.20)

option(HOST_TESTS "Build the native diagnostic logic tests" OFF)
if(HOST_TESTS)
    project(console_logic_tests C)
    enable_testing()
    add_executable(console_logic_tests tests/logic_test.c Core/Src/diagnostic_logic.c)
    target_include_directories(console_logic_tests PRIVATE Core/Inc)
    target_compile_features(console_logic_tests PRIVATE c_std_11)
    target_compile_options(console_logic_tests PRIVATE -Wall -Wextra -Werror)
    add_test(NAME diagnostic_logic COMMAND console_logic_tests)
    add_executable(console_ui_tests tests/workflow_test.c Core/Src/diagnostics.c Core/Src/diagnostic_logic.c)
    target_include_directories(console_ui_tests PRIVATE tests/fakes Core/Inc)
    target_compile_features(console_ui_tests PRIVATE c_std_11)
    target_compile_options(console_ui_tests PRIVATE -Wall -Wextra -Werror)
    add_test(NAME diagnostic_workflow COMMAND console_ui_tests)
    return()
endif()

project(portableconsole VERSION 0.1.0 LANGUAGES C ASM)
set(FIRMWARE_VERSION "v${PROJECT_VERSION}-hardware-test")
option(HARDWARE_TEST_FIRMWARE "Enable Hardware Test Firmware" ON)
option(RGB_COMMON_ANODE "Invert RGB output levels" OFF)
option(SD_CARD_DETECT_PD4 "Use active-low PD4 after verifying the board jumper" OFF)
option(TFT_BGR "Use BGR in the ST7789V MADCTL register" OFF)
option(TFT_INVERT "Enable ST7789V display inversion" ON)
set(TFT_ROTATION "0x60" CACHE STRING "Landscape MADCTL orientation bits")
set(STM32_CUBE_H7_ROOT "${CMAKE_SOURCE_DIR}/build/stm32cubeh7" CACHE PATH "STM32CubeH7 v1.13.0 source tree")

set(device "${STM32_CUBE_H7_ROOT}/Drivers/CMSIS/Device/ST/STM32H7xx")
set(hal "${STM32_CUBE_H7_ROOT}/Drivers/STM32H7xx_HAL_Driver")
set(fatfs "${STM32_CUBE_H7_ROOT}/Middlewares/Third_Party/FatFs/src")
if(NOT EXISTS "${device}/Include/stm32h750xx.h" OR NOT EXISTS "${hal}/Src/stm32h7xx_hal.c"
   OR (HARDWARE_TEST_FIRMWARE AND NOT EXISTS "${fatfs}/ff.c"))
    message(FATAL_ERROR "Set STM32_CUBE_H7_ROOT to STM32CubeH7 v1.13.0 with HAL, CMSIS Device and FatFs initialized. See HARDWARE_TEST.md.")
endif()

set(arch -mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard)
execute_process(COMMAND "${CMAKE_C_COMPILER}" ${arch} -print-file-name=nano.specs
    OUTPUT_VARIABLE nano_specs OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT IS_ABSOLUTE "${nano_specs}" OR NOT EXISTS "${nano_specs}")
    message(FATAL_ERROR "Arm GNU Toolchain with Newlib Nano is required. Use -DARM_GNU_TOOLCHAIN_BIN=/path/to/arm-none-eabi/bin.")
endif()

set(linker "${CMAKE_SOURCE_DIR}/STM32H750VBTX_FLASH.ld")
add_executable(portableconsole
    Startup/startup_stm32h750vbtx.s
    Core/Src/main.c Core/Src/board.c
    Core/Src/stm32h7xx_it.c Core/Src/stm32h7xx_hal_msp.c
    Sources/syscalls.c Sources/sysmem.c
    "${device}/Source/Templates/system_stm32h7xx.c")
if(HARDWARE_TEST_FIRMWARE)
    target_sources(portableconsole PRIVATE
        Core/Src/diagnostics.c Core/Src/diagnostic_logic.c Core/Src/ui.c
        Core/Src/drivers/display.c Core/Src/drivers/buttons.c Core/Src/drivers/rgb_led.c
        Core/Src/drivers/audio.c Core/Src/drivers/battery.c Core/Src/drivers/sdcard.c)
endif()
set_property(TARGET portableconsole PROPERTY SUFFIX .elf)
set_property(TARGET portableconsole APPEND PROPERTY LINK_DEPENDS "${linker}")
target_compile_features(portableconsole PRIVATE c_std_11)
target_include_directories(portableconsole PRIVATE Core/Inc)
target_include_directories(portableconsole SYSTEM PRIVATE
    "${device}/Include" "${STM32_CUBE_H7_ROOT}/Drivers/CMSIS/Include" "${hal}/Inc" "${fatfs}")
target_compile_definitions(portableconsole PRIVATE STM32H750xx USE_HAL_DRIVER HSE_VALUE=25000000U
    HARDWARE_TEST_FIRMWARE=$<BOOL:${HARDWARE_TEST_FIRMWARE}>
    RGB_COMMON_ANODE=$<BOOL:${RGB_COMMON_ANODE}> SD_CARD_DETECT_PD4=$<BOOL:${SD_CARD_DETECT_PD4}>
    TFT_BGR=$<BOOL:${TFT_BGR}> TFT_INVERT=$<BOOL:${TFT_INVERT}>
    TFT_ROTATION=${TFT_ROTATION}
    FW_VERSION="${FIRMWARE_VERSION}")
target_compile_options(portableconsole PRIVATE ${arch}
    $<$<COMPILE_LANGUAGE:C>:-Wall;-Wextra;-Werror;-ffunction-sections;-fdata-sections;-fstack-usage>)
# GCC and GNU as can record either the logical or physical checkout path.
file(REAL_PATH "${CMAKE_SOURCE_DIR}" real_source_dir)
set(source_paths "${CMAKE_SOURCE_DIR}" "${real_source_dir}")
list(REMOVE_DUPLICATES source_paths)
foreach(path IN LISTS source_paths)
    target_compile_options(portableconsole PRIVATE "-ffile-prefix-map=${path}=."
        "$<$<COMPILE_LANGUAGE:ASM>:-Wa,--debug-prefix-map=${path}=.>")
endforeach()

set(hal_modules hal hal_cortex hal_rcc hal_rcc_ex hal_gpio hal_pwr hal_pwr_ex hal_flash hal_flash_ex)
if(HARDWARE_TEST_FIRMWARE)
    list(APPEND hal_modules hal_adc hal_adc_ex hal_dac hal_dac_ex hal_spi hal_dma hal_dma_ex hal_tim hal_tim_ex)
    include(cmake/BoundSdkSd.cmake)
    console_sd_sources("${hal}" sd_sources)
    target_sources(portableconsole PRIVATE "${fatfs}/ff.c" ${sd_sources})
    set_source_files_properties("${fatfs}/ff.c" PROPERTIES COMPILE_OPTIONS "-Wno-error")
endif()
foreach(module IN LISTS hal_modules)
    set(source "${hal}/Src/stm32h7xx_${module}.c")
    target_sources(portableconsole PRIVATE "${source}")
    set_source_files_properties("${source}" PROPERTIES COMPILE_OPTIONS "-Wno-error")
endforeach()

target_link_options(portableconsole PRIVATE ${arch} --specs=nano.specs --specs=nosys.specs
    "-T${linker}" "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/portableconsole.map,--gc-sections,--print-memory-usage")
add_custom_command(TARGET portableconsole POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:portableconsole> "${CMAKE_CURRENT_BINARY_DIR}/portableconsole.hex"
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:portableconsole> "${CMAKE_CURRENT_BINARY_DIR}/portableconsole.bin"
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:portableconsole>
    BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/portableconsole.hex" "${CMAKE_CURRENT_BINARY_DIR}/portableconsole.bin"
               "${CMAKE_CURRENT_BINARY_DIR}/portableconsole.map"
    VERBATIM)


if(HARDWARE_TEST_FIRMWARE AND CMAKE_BUILD_TYPE STREQUAL "MinSizeRel")
    add_custom_target(release-checksums ALL
        COMMAND "${CMAKE_COMMAND}" "-DARTIFACT_DIR=${CMAKE_CURRENT_BINARY_DIR}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/WriteReleaseChecksums.cmake"
        DEPENDS portableconsole
        BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/SHA256SUMS.txt"
        VERBATIM)
endif()
