cmake_minimum_required(VERSION 3.20)

set(BRINGUP_TEST "" CACHE STRING "Build one isolated STM32H750 bring-up image")
if(BRINGUP_TEST)
    project(console_bringup LANGUAGES C ASM)
    add_subdirectory(bringup)
    return()
endif()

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
    add_executable(st7789_bringup_test tests/st7789_bringup_test.c bringup/st7789/panel.c)
    target_include_directories(st7789_bringup_test PRIVATE bringup/st7789)
    target_compile_features(st7789_bringup_test PRIVATE c_std_11)
    target_compile_options(st7789_bringup_test PRIVATE -Wall -Wextra -Werror)
    add_test(NAME st7789_wire_protocol COMMAND st7789_bringup_test)
    add_executable(controlled_cs_test tests/controlled_cs_test.c bringup/display_cs/spi.c)
    target_include_directories(controlled_cs_test PRIVATE bringup/display_cs)
    target_compile_features(controlled_cs_test PRIVATE c_std_11)
    target_compile_options(controlled_cs_test PRIVATE -Wall -Wextra -Werror)
    add_test(NAME controlled_cs_wire_protocol COMMAND controlled_cs_test)
    add_executable(hardware_spi_link_test tests/hardware_spi_link_test.c bringup/display_hw_spi/link.c)
    target_include_directories(hardware_spi_link_test PRIVATE bringup/display_hw_spi)
    target_compile_features(hardware_spi_link_test PRIVATE c_std_11)
    target_compile_options(hardware_spi_link_test PRIVATE -Wall -Wextra -Werror)
    add_test(NAME hardware_spi_link COMMAND hardware_spi_link_test)
    add_executable(display_dma_test tests/display_dma_test.c bringup/display_dma/job.c
        bringup/display_dma/render.c bringup/display_dma/profile.c)
    target_include_directories(display_dma_test PRIVATE bringup/display_dma)
    target_compile_features(display_dma_test PRIVATE c_std_11)
    target_compile_options(display_dma_test PRIVATE -Wall -Wextra -Werror)
    add_test(NAME display_dma_state_machine COMMAND display_dma_test)
    add_executable(display_dma_protocol_test tests/display_dma_protocol_test.c bringup/display_dma/lcd.c)
    target_include_directories(display_dma_protocol_test PRIVATE bringup/display_dma)
    target_compile_features(display_dma_protocol_test PRIVATE c_std_11)
    target_compile_options(display_dma_protocol_test PRIVATE -Wall -Wextra -Werror)
    add_test(NAME display_dma_lcd_protocol COMMAND display_dma_protocol_test)
    add_executable(performance_clock_test tests/performance_clock_test.c bringup/performance_clock/validate.c)
    target_include_directories(performance_clock_test PRIVATE bringup/performance_clock)
    target_compile_features(performance_clock_test PRIVATE c_std_11)
    target_compile_options(performance_clock_test PRIVATE -Wall -Wextra -Werror)
    add_test(NAME performance_clock_checks COMMAND performance_clock_test)
    add_executable(highspeed_display_test tests/highspeed_display_test.c
        bringup/display_highspeed/patterns.c bringup/display_dma/profile.c)
    target_include_directories(highspeed_display_test PRIVATE bringup/display_highspeed)
    target_compile_features(highspeed_display_test PRIVATE c_std_11)
    target_compile_options(highspeed_display_test PRIVATE -Wall -Wextra -Werror)
    add_test(NAME highspeed_frame_and_clock COMMAND highspeed_display_test)
    add_executable(graphics_test tests/graphics_test.c graphics/src/graphics_surface.c
        graphics/src/graphics_cpu.c graphics/src/graphics_framebuffer.c graphics/src/graphics_primitives.c)
    target_include_directories(graphics_test PRIVATE graphics/include)
    target_compile_features(graphics_test PRIVATE c_std_11)
    target_compile_options(graphics_test PRIVATE -Wall -Wextra -Werror)
    add_test(NAME graphics_api COMMAND graphics_test)

    add_executable(input_rgb_test tests/input_rgb_test.c input/src/input.c rgb/src/rgb.c)
    target_include_directories(input_rgb_test PRIVATE input/include rgb/include)
    target_compile_features(input_rgb_test PRIVATE c_std_11)
    target_compile_options(input_rgb_test PRIVATE -Wall -Wextra -Werror)
    add_test(NAME input_rgb_logic COMMAND input_rgb_test)
    add_executable(graphics_transport_test tests/graphics_transport_test.c
        bringup/graphics_dma2d/transport.c bringup/display_dma/job.c
        graphics/src/graphics_surface.c graphics/src/graphics_framebuffer.c graphics/src/graphics_cpu.c)
    target_include_directories(graphics_transport_test PRIVATE graphics/include bringup/graphics_dma2d)
    target_compile_features(graphics_transport_test PRIVATE c_std_11)
    target_compile_options(graphics_transport_test PRIVATE -Wall -Wextra -Werror)
    add_test(NAME graphics_spi_transport COMMAND graphics_transport_test)
    set(storage_sdk "${STM32_CUBE_H7_ROOT}" CACHE PATH "STM32CubeH7 for Storage host tests")
    if(NOT storage_sdk)
        set(storage_sdk "${CMAKE_SOURCE_DIR}/build/stm32cubeh7")
    endif()
    set(storage_fat "${storage_sdk}/Middlewares/Third_Party/FatFs/src")
    if(EXISTS "${storage_fat}/ff.c")
        add_executable(storage_test tests/storage_test.c storage/src/storage.c storage/src/path.c
                       ui/xmb_storage.c ui/preferences.c ui/media.c ui/manifest.c ui/xmb.c
                       "${storage_fat}/ff.c" "${storage_fat}/option/unicode.c")
        target_include_directories(storage_test PRIVATE storage/include storage/src storage/fatfs ui input/include "${storage_fat}")
        target_compile_features(storage_test PRIVATE c_std_11)
        add_test(NAME storage_fat_images COMMAND storage_test)
    else()
        message(STATUS "Storage host tests require STM32CubeH7 FatFs sources. Set storage_sdk.")
    endif()
    add_executable(console_integration_test tests/console_integration_test.c
        firmware/storage_diagnostics.c storage/src/path.c)
    target_include_directories(console_integration_test PRIVATE storage/include input/include rgb/include graphics/include)
    target_compile_features(console_integration_test PRIVATE c_std_11)
    target_compile_options(console_integration_test PRIVATE -Wall -Wextra -Werror)
    add_test(NAME console_integrated_storage COMMAND console_integration_test)
    add_executable(system_read_policy_test tests/system_read_policy_test.c)
    target_include_directories(system_read_policy_test PRIVATE system storage/include input/include)
    target_compile_features(system_read_policy_test PRIVATE c_std_11)
    target_compile_options(system_read_policy_test PRIVATE -Wall -Wextra -Werror)
    add_test(NAME system_read_policy COMMAND system_read_policy_test)
    add_executable(xmb_test tests/xmb_test.c ui/xmb.c ui/manifest.c ui/xmb_storage.c ui/xmb_render.c
        ui/preferences.c ui/media.c ui/locale.c ui/chord.c battery/battery.c storage/src/path.c
        graphics/src/graphics_surface.c graphics/src/graphics_cpu.c graphics/src/graphics_primitives.c)
    target_include_directories(xmb_test PRIVATE ui battery storage/include input/include graphics/include rgb/include)
    target_compile_features(xmb_test PRIVATE c_std_11)
    target_compile_options(xmb_test PRIVATE -Wall -Wextra -Werror)
    add_test(NAME xmb_shell COMMAND xmb_test)
    add_executable(battery_test tests/battery_test.c battery/battery.c battery/adc.c)
    target_include_directories(battery_test PRIVATE battery rgb/include)
    target_compile_features(battery_test PRIVATE c_std_11)
    target_compile_options(battery_test PRIVATE -Wall -Wextra -Werror)
    add_test(NAME battery_monitor COMMAND battery_test)
    add_executable(game_elf_test tests/game_elf_test.c game/elf.c)
    target_include_directories(game_elf_test PRIVATE game)
    target_compile_features(game_elf_test PRIVATE c_std_11)
    target_compile_options(game_elf_test PRIVATE -Wall -Wextra -Werror)
    add_test(NAME game_elf_loader COMMAND game_elf_test)
    add_executable(game_storage_test tests/game_storage_test.c game/elf.c game/storage.c game/path.c ui/manifest.c)
    target_include_directories(game_storage_test PRIVATE tests/game_fakes game game/sdk ui storage/include input/include)
    target_compile_features(game_storage_test PRIVATE c_std_11)
    target_compile_options(game_storage_test PRIVATE -Wall -Wextra -Werror)
    add_test(NAME game_storage_cleanup COMMAND game_storage_test)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME game_dump_decoder
            COMMAND "${CMAKE_COMMAND}" -E env "PYTHONPATH=${CMAKE_CURRENT_SOURCE_DIR}/scripts"
                "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/game_dump_test.py")
        add_test(NAME battery_dump_decoder
            COMMAND "${CMAKE_COMMAND}" -E env "PYTHONPATH=${CMAKE_CURRENT_SOURCE_DIR}/scripts"
                "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/battery_dump_test.py")
        add_test(NAME xmb_dump_decoder
            COMMAND "${CMAKE_COMMAND}" -E env "PYTHONPATH=${CMAKE_CURRENT_SOURCE_DIR}/scripts"
                "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/xmb_dump_test.py")
        add_test(NAME rtos_dump_decoder
            COMMAND "${CMAKE_COMMAND}" -E env "PYTHONPATH=${CMAKE_CURRENT_SOURCE_DIR}/scripts"
                "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/rtos_dump_test.py")
        add_test(NAME console_dump_decoder
            COMMAND "${CMAKE_COMMAND}" -E env "PYTHONPATH=${CMAKE_CURRENT_SOURCE_DIR}/scripts"
                "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/console_dump_test.py")
        add_test(NAME storage_dump_decoder
            COMMAND "${CMAKE_COMMAND}" -E env "PYTHONPATH=${CMAKE_CURRENT_SOURCE_DIR}/scripts"
                "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/storage_dump_test.py")
        add_test(NAME lcd_dump_decoder
            COMMAND "${CMAKE_COMMAND}" -E env "PYTHONPATH=${CMAKE_SOURCE_DIR}/scripts"
                    "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/decode_lcd_dump_test.py")
    endif()
    return()
endif()

project(portableconsole VERSION 0.5.0 LANGUAGES C ASM)
set(FIRMWARE_VERSION "v${PROJECT_VERSION}-game-runtime")
set(CONSOLE_INTEGRATED TRUE)
set(GRAPHICS_SCK_HZ "40000000" CACHE STRING "LCD SPI clock in Hz")
add_subdirectory(bringup)

if(CMAKE_BUILD_TYPE STREQUAL "MinSizeRel")
    add_custom_target(release-checksums ALL
        COMMAND "${CMAKE_COMMAND}" "-DARTIFACT_DIR=${CMAKE_BINARY_DIR}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/WriteReleaseChecksums.cmake"
        DEPENDS portableconsole
        BYPRODUCTS "${CMAKE_BINARY_DIR}/SHA256SUMS.txt"
        VERBATIM)
endif()


if(CMAKE_BUILD_TYPE STREQUAL "MinSizeRel" AND GRAPHICS_SCK_HZ STREQUAL "40000000")
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        set(CONSOLE_ARTIFACT_DIR "${CMAKE_BINARY_DIR}/../artifacts" CACHE PATH "Release staging directory")
        set(CONSOLE_FALLBACK_DIR "${CMAKE_BINARY_DIR}/../fallback" CACHE PATH "Built 12.5 MHz fallback")
        add_custom_target(release-package
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${CONSOLE_ARTIFACT_DIR}"
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/scripts/package_diagnostics.py"
                    --source "${CMAKE_SOURCE_DIR}" --diagnostics "${CMAKE_SOURCE_DIR}/build/bringup"
                    --fallback "${CONSOLE_FALLBACK_DIR}" --sdk "${STM32_CUBE_H7_ROOT}"
                    --output "${CONSOLE_ARTIFACT_DIR}/hardware-diagnostics.zip"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${CMAKE_BINARY_DIR}/portableconsole.elf" "${CMAKE_BINARY_DIR}/portableconsole.hex"
                    "${CMAKE_BINARY_DIR}/portableconsole.bin" "${CMAKE_BINARY_DIR}/portableconsole.map"
                    "${CONSOLE_ARTIFACT_DIR}"
            COMMAND "${CMAKE_COMMAND}" "-DARTIFACT_DIR=${CONSOLE_ARTIFACT_DIR}"
                    -DMANIFEST_NAME=SHA256SUMS -DWITH_DIAGNOSTICS=ON
                    -P "${CMAKE_SOURCE_DIR}/cmake/WriteReleaseChecksums.cmake"
            DEPENDS portableconsole
            VERBATIM)
    endif()
endif()
