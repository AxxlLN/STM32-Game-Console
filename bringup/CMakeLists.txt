set(lcd_images 04-display-st7789-test 05-display-bitbang-test)
set(images 01-gpio-test 02-clock-test 03-display-test ${lcd_images}
    06-display-gpio-test 07-display-id-test 08-display-ili9341-test 09-display-controlled-cs-test
    10-display-hardware-spi-test 11-display-dma-test 12-performance-clock-test 13-display-highspeed-test 14-graphics-dma2d-test 15-input-rgb-test 16-storage-sdmmc-test)
if(NOT CONSOLE_INTEGRATED AND NOT BRINGUP_TEST IN_LIST images)
    message(FATAL_ERROR "BRINGUP_TEST must name one of: ${images}")
endif()
set(STM32_CUBE_H7_ROOT "${CMAKE_SOURCE_DIR}/build/stm32cubeh7" CACHE PATH "STM32CubeH7 v1.13.0 source tree")
set(cmsis "${STM32_CUBE_H7_ROOT}/Drivers/CMSIS")
if(NOT EXISTS "${cmsis}/Include/core_cm7.h" OR
   NOT EXISTS "${cmsis}/Device/ST/STM32H7xx/Include/stm32h750xx.h")
    message(FATAL_ERROR "STM32CubeH7 CMSIS core and device headers are required. See BRINGUP_AUDIT.md.")
endif()

set(image "${BRINGUP_TEST}")
set(linker "${CMAKE_CURRENT_SOURCE_DIR}/bringup.ld")
set(arch -mcpu=cortex-m7 -mthumb -mfloat-abi=soft)
set(output "${CMAKE_BINARY_DIR}/${image}")
if(CONSOLE_INTEGRATED)
    set(image portableconsole)
    set(output "${CMAKE_BINARY_DIR}/${image}")
    set(linker "${PROJECT_SOURCE_DIR}/system/memory.ld")
    set(arch -mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard)
    set(kernel "${PROJECT_SOURCE_DIR}/third_party/FreeRTOS-Kernel")
    set(port "${kernel}/portable/GCC/ARM_CM4F")
    add_executable(${image} startup.S platform.c
        ../firmware/platform.c ../firmware/application.c ../firmware/storage_diagnostics.c
        ../system/system_core.c ../system/storage_task.c
        ../game/runtime.c ../game/storage.c ../game/elf.c ../game/path.c
        ../battery/battery.c ../battery/adc.c ../battery/stm32_adc.c ../battery/service.c
        ../ui/xmb.c ../ui/manifest.c ../ui/xmb_storage.c ../ui/xmb_render.c ../ui/xmb_app.c
        ../ui/preferences.c ../ui/media.c ../ui/locale.c ../ui/rtc.c ../ui/overlay.c ../ui/chord.c
        "${kernel}/tasks.c" "${kernel}/queue.c" "${kernel}/list.c" "${port}/port.c")
    target_include_directories(${image} PRIVATE "${PROJECT_SOURCE_DIR}/system" "${PROJECT_SOURCE_DIR}/ui")
    target_include_directories(${image} SYSTEM PRIVATE "${kernel}/include" "${port}")
    set(BATTERY_DIVIDER_PPM 2000000 CACHE STRING "Battery divider multiplier in parts per million")
    if(NOT BATTERY_DIVIDER_PPM MATCHES "^[1-4][0-9][0-9][0-9][0-9][0-9][0-9]$" OR
       BATTERY_DIVIDER_PPM GREATER 4000000)
        message(FATAL_ERROR "BATTERY_DIVIDER_PPM must be an integer from 1000000 to 4000000")
    endif()
    target_include_directories(${image} PRIVATE "${PROJECT_SOURCE_DIR}/battery" "${PROJECT_SOURCE_DIR}/game/sdk")
    target_compile_definitions(${image} PRIVATE CONSOLE_RTOS=1 BATTERY_DIVIDER_PPM=${BATTERY_DIVIDER_PPM})
    target_compile_definitions(${image} PRIVATE FW_VERSION="${FIRMWARE_VERSION}")
    file(REAL_PATH "${CMAKE_SOURCE_DIR}" real_source)
    file(REAL_PATH "${CMAKE_BINARY_DIR}" real_binary)
    # GCC applies the last matching map. Put the nested build prefix last.
    set(paths "${CMAKE_SOURCE_DIR}" "${real_source}" "${CMAKE_BINARY_DIR}" "${real_binary}")
    list(REMOVE_DUPLICATES paths)
    foreach(path IN LISTS paths)
        target_compile_options(${image} PRIVATE "-ffile-prefix-map=${path}=."
            "$<$<COMPILE_LANGUAGE:ASM>:-Wa,--debug-prefix-map=${path}=.>")
    endforeach()
    target_compile_options(${image} PRIVATE "$<$<CONFIG:Debug>:-Og>")
elseif(image STREQUAL "12-performance-clock-test")
    set(linker "${CMAKE_CURRENT_SOURCE_DIR}/performance_clock/memory.ld")
    add_executable(${image} startup.S platform.c 11-display-dma-test.c)
elseif(image STREQUAL "13-display-highspeed-test")
    set(linker "${CMAKE_CURRENT_SOURCE_DIR}/display_highspeed/memory.ld")
    add_executable(${image} startup.S platform.c "${image}.c")
elseif(image STREQUAL "14-graphics-dma2d-test")
    set(linker "${CMAKE_CURRENT_SOURCE_DIR}/graphics_dma2d/memory.ld")
    add_executable(${image} startup.S platform.c "${image}.c")
elseif(image STREQUAL "16-storage-sdmmc-test")
    set(linker "${CMAKE_CURRENT_SOURCE_DIR}/storage/memory.ld")
    add_executable(${image} startup.S platform.c "${image}.c")
elseif(image STREQUAL "15-input-rgb-test")
    set(linker "${CMAKE_CURRENT_SOURCE_DIR}/input_rgb/memory.ld")
    add_executable(${image} startup.S platform.c "${image}.c")
else()
    add_executable(${image} startup.S platform.c "${image}.c")
endif()
if(image IN_LIST lcd_images)
    target_sources(${image} PRIVATE st7789/main.c st7789/panel.c)
endif()
if(image STREQUAL "08-display-ili9341-test")
    target_sources(${image} PRIVATE 05-display-bitbang-test.c st7789/panel.c)
endif()
if(image STREQUAL "09-display-controlled-cs-test")
    target_sources(${image} PRIVATE display_cs/spi.c st7789/panel.c)
endif()
if(image STREQUAL "10-display-hardware-spi-test")
    option(DISPLAY_SPI_EXPERIMENTAL "Also test 16 and 25 MHz beyond the LCD specification" OFF)
    target_compile_definitions(${image} PRIVATE DISPLAY_SPI_EXPERIMENTAL=$<BOOL:${DISPLAY_SPI_EXPERIMENTAL}>)
    target_sources(${image} PRIVATE
        display_hw_spi/stm32_spi.c display_hw_spi/link.c display_cs/spi.c st7789/panel.c)
endif()
if(image STREQUAL "11-display-dma-test")
    option(DISPLAY_DMA_DCACHE "Enable D-Cache and clean DMA TX buffers" OFF)
    option(DISPLAY_DMA_CPU200 "Use the 200 MHz CPU profile with the same SPI frequencies" OFF)
    set(DISPLAY_DMA_PROFILE "word" CACHE STRING "DMA profile")
    set(DISPLAY_DMA_RATE_HZ "0" CACHE STRING "Isolated DMA rate, or 0 for the standard sweep")
    set(DISPLAY_DMA_BUFFER "both" CACHE STRING "Isolated framebuffer: both, 0 or 1")
    set(DISPLAY_DMA_REPEAT "16" CACHE STRING "Isolated frame repeats per framebuffer")
    set(dma_profiles control word word-incr4 word-vhigh word-fifo-half word-spi4 word-spi8 word-prime)
    set(dma_buffers both 0 1)
    list(FIND dma_profiles "${DISPLAY_DMA_PROFILE}" dma_profile)
    list(FIND dma_buffers "${DISPLAY_DMA_BUFFER}" dma_buffer)
    if(dma_profile LESS 0 OR dma_buffer LESS 0 OR
       NOT DISPLAY_DMA_RATE_HZ MATCHES "^(0|8000000|12500000)$" OR
       NOT DISPLAY_DMA_REPEAT MATCHES "^[1-9][0-9]?[0-9]?$" OR DISPLAY_DMA_REPEAT GREATER 256)
        message(FATAL_ERROR "Invalid image 11 profile, rate, buffer or repeat value")
    endif()
    target_compile_definitions(${image} PRIVATE
        DISPLAY_DMA_DCACHE=$<BOOL:${DISPLAY_DMA_DCACHE}> DISPLAY_DMA_CPU200=$<BOOL:${DISPLAY_DMA_CPU200}>
        DISPLAY_DMA_PROFILE=${dma_profile} DISPLAY_DMA_RATE_HZ=${DISPLAY_DMA_RATE_HZ}
        DISPLAY_DMA_BUFFER=${dma_buffer} DISPLAY_DMA_REPEAT=${DISPLAY_DMA_REPEAT})
    target_sources(${image} PRIVATE display_dma/clock.c display_dma/stm32.c display_dma/job.c
        display_dma/lcd.c display_dma/render.c display_dma/profile.c display_hw_spi/link.c)
endif()
if(image STREQUAL "12-performance-clock-test")
    if(NOT PERFORMANCE_CPU_MHZ MATCHES "^(200|400|480)$")
        message(FATAL_ERROR "Stage 12 CPU clock must be 200, 400 or 480 MHz")
    endif()
    option(PERFORMANCE_CACHE "Enable both CPU caches" OFF)
    target_compile_definitions(${image} PRIVATE PERFORMANCE_CPU_MHZ=${PERFORMANCE_CPU_MHZ}
        DISPLAY_DMA_PROFILE=1 DISPLAY_DMA_RATE_HZ=0 DISPLAY_DMA_BUFFER=0 DISPLAY_DMA_REPEAT=16
        DISPLAY_DMA_DCACHE=$<BOOL:${PERFORMANCE_CACHE}>)
    target_sources(${image} PRIVATE performance_clock/clock.c performance_clock/performance.c
        performance_clock/validate.c display_dma/stm32.c display_dma/job.c display_dma/lcd.c
        display_dma/render.c display_dma/profile.c display_hw_spi/link.c)
    # Base PCS across the image; only the FPU benchmark generates FP instructions.
    set_source_files_properties(performance_clock/validate.c PROPERTIES
        COMPILE_OPTIONS "-mfloat-abi=softfp;-mfpu=fpv5-d16")
endif()
if(image STREQUAL "13-display-highspeed-test")
    if(NOT HIGH_SCK_HZ MATCHES "^(12500000|16000000|20000000|25000000|32000000|40000000)$")
        message(FATAL_ERROR "Stage 13 requires one rated matrix frequency up to 40 MHz")
    endif()
    set(HIGH_DMA_PROFILE "control" CACHE STRING "Stage 13 FIFO experiment")
    set(high_dma_profiles control incr4 vhigh half spi4 spi8 prime optimized)
    # Stage 11/12 ABI IDs. ID 0 belongs to the old byte-wide Stage 11 control.
    list(FIND high_dma_profiles "${HIGH_DMA_PROFILE}" high_dma_index)
    if(high_dma_index LESS 0)
        message(FATAL_ERROR "Unknown Stage 13 DMA profile: ${HIGH_DMA_PROFILE}")
    endif()
    math(EXPR high_dma_id "${high_dma_index} + 1")
    option(HIGH_STRESS_ENABLED "Run 30 minutes after meeting the pipeline target" OFF)
    option(HIGH_STATIC_ENABLED "Hold each Stage 13 reference frame at 12.5 MHz" OFF)
    if(HIGH_STATIC_ENABLED)
        if(HIGH_STRESS_ENABLED OR NOT HIGH_SCK_HZ STREQUAL "12500000")
            message(FATAL_ERROR "Static pattern verification requires the independent 12.5 MHz build")
        endif()
        target_compile_definitions(${image} PRIVATE HIGH_STATIC_ENABLED=1)
    endif()
    if(HIGH_STRESS_ENABLED AND NOT HIGH_SCK_HZ STREQUAL "40000000")
        message(FATAL_ERROR "The Stage 13 stress preset requires the selected 40 MHz rate")
    endif()
    if(HIGH_STRESS_ENABLED AND HIGH_DMA_PROFILE STREQUAL "optimized")
        target_compile_definitions(${image} PRIVATE HIGH_STRESS_TELEMETRY)
    endif()
    target_compile_definitions(${image} PRIVATE PERFORMANCE_CPU_MHZ=480 DISPLAY_HIGHSPEED
        HIGH_SCK_HZ=${HIGH_SCK_HZ} HIGH_STRESS_ENABLED=$<BOOL:${HIGH_STRESS_ENABLED}>
        DISPLAY_DMA_PROFILE=${high_dma_id} DISPLAY_DMA_DCACHE=1)
    target_sources(${image} PRIVATE performance_clock/clock.c performance_clock/performance.c
        performance_clock/validate.c display_highspeed/patterns.c display_dma/stm32.c
        display_dma/job.c display_dma/lcd.c display_dma/profile.c display_hw_spi/link.c)
    set_source_files_properties(performance_clock/validate.c PROPERTIES
        COMPILE_OPTIONS "-mfloat-abi=softfp;-mfpu=fpv5-d16")
endif()
if(CONSOLE_INTEGRATED OR image STREQUAL "14-graphics-dma2d-test" OR image STREQUAL "15-input-rgb-test" OR image STREQUAL "16-storage-sdmmc-test")
    if(NOT GRAPHICS_SCK_HZ MATCHES "^(12500000|40000000)$")
        message(FATAL_ERROR "Stage 14 uses the tested SPI profiles at 12.5 or 40 MHz")
    endif()
    if(GRAPHICS_SCK_HZ STREQUAL "12500000")
        set(graphics_spi_profile 1)
    else()
        set(graphics_spi_profile 8)
    endif()
    target_compile_definitions(${image} PRIVATE GRAPHICS_STAGE14 PERFORMANCE_CPU_MHZ=480
        DISPLAY_HIGHSPEED HIGH_SCK_HZ=${GRAPHICS_SCK_HZ}
        DISPLAY_DMA_PROFILE=${graphics_spi_profile} DISPLAY_DMA_DCACHE=1)
    set(graphics "${PROJECT_SOURCE_DIR}/graphics")
    target_include_directories(${image} PRIVATE "${graphics}/include")
    target_sources(${image} PRIVATE graphics_dma2d/transport.c performance_clock/clock.c
        performance_clock/performance.c performance_clock/validate.c display_highspeed/patterns.c
        display_dma/stm32.c display_dma/job.c display_dma/lcd.c display_dma/profile.c
        display_hw_spi/link.c "${graphics}/src/graphics_surface.c" "${graphics}/src/graphics_cpu.c"
        "${graphics}/src/graphics_framebuffer.c" "${graphics}/src/graphics_primitives.c"
        "${graphics}/src/graphics_dma2d.c")
    target_link_libraries(${image} PRIVATE gcc)
    if(NOT CONSOLE_INTEGRATED)
        set_source_files_properties(performance_clock/validate.c PROPERTIES
            COMPILE_OPTIONS "-mfloat-abi=softfp;-mfpu=fpv5-d16")
    endif()
endif()
if(CONSOLE_INTEGRATED OR image STREQUAL "15-input-rgb-test" OR image STREQUAL "16-storage-sdmmc-test")
    option(INPUT_RGB_ACTIVE_LOW "Invert PE7-PE9 for a common-anode RGB LED" OFF)
    target_compile_definitions(${image} PRIVATE INPUT_RGB_ACTIVE_LOW=$<BOOL:${INPUT_RGB_ACTIVE_LOW}>)
    target_include_directories(${image} PRIVATE "${PROJECT_SOURCE_DIR}/input/include" "${PROJECT_SOURCE_DIR}/rgb/include")
    target_sources(${image} PRIVATE input_rgb/gpio.c "${PROJECT_SOURCE_DIR}/input/src/input.c"
                   "${PROJECT_SOURCE_DIR}/rgb/src/rgb.c")
endif()
if(CONSOLE_INTEGRATED OR image STREQUAL "16-storage-sdmmc-test")
    include("${PROJECT_SOURCE_DIR}/cmake/BoundSdkSd.cmake")
    set(sd_hal "${STM32_CUBE_H7_ROOT}/Drivers/STM32H7xx_HAL_Driver")
    set(sd_fat "${STM32_CUBE_H7_ROOT}/Middlewares/Third_Party/FatFs/src")
    set(storage "${PROJECT_SOURCE_DIR}/storage")
    console_sd_sources("${sd_hal}" sd_sdk_sources)
    target_include_directories(${image} PRIVATE "${storage}/fatfs" "${storage}/include")
    target_include_directories(${image} SYSTEM PRIVATE "${sd_fat}" "${sd_hal}/Inc" "${PROJECT_SOURCE_DIR}/Core/Inc")
    target_sources(${image} PRIVATE "${storage}/src/storage.c" "${storage}/src/sdmmc.c" "${storage}/src/path.c"
        ${sd_sdk_sources} "${sd_fat}/ff.c" "${sd_fat}/option/unicode.c")
    set_source_files_properties("${sd_fat}/ff.c" PROPERTIES COMPILE_OPTIONS "-Wno-overflow")
    target_link_libraries(${image} PRIVATE c)
    target_link_options(${image} PRIVATE --specs=nano.specs --specs=nosys.specs)
endif()
set_target_properties(${image} PROPERTIES
    SUFFIX .elf RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}" LINK_DEPENDS "${linker}")
target_include_directories(${image} SYSTEM PRIVATE "${cmsis}/Include" "${cmsis}/Device/ST/STM32H7xx/Include")
target_compile_definitions(${image} PRIVATE STM32H750xx)
target_compile_features(${image} PRIVATE c_std_11)
target_compile_options(${image} PRIVATE ${arch}
    $<$<COMPILE_LANGUAGE:C>:-g3;-Wall;-Wextra;-Werror;-ffreestanding;-fno-builtin;-ffunction-sections;-fdata-sections;-fstack-usage>)
target_link_options(${image} PRIVATE ${arch} -nostdlib "-T${linker}"
    "-Wl,-Map=${output}.map,--gc-sections,--print-memory-usage,-z,noexecstack")
add_custom_command(TARGET ${image} POST_BUILD
    COMMAND "${CMAKE_OBJCOPY}" -O ihex "$<TARGET_FILE:${image}>" "${output}.hex"
    COMMAND "${CMAKE_OBJCOPY}" -O binary "$<TARGET_FILE:${image}>" "${output}.bin"
    COMMAND "${CMAKE_SIZE}" "$<TARGET_FILE:${image}>"
    BYPRODUCTS "${output}.hex" "${output}.bin" "${output}.map"
    VERBATIM)
