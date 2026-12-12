cmake_minimum_required(VERSION 3.20)
project(console_demo LANGUAGES C)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_executable(game demo.c)
set_target_properties(game PROPERTIES SUFFIX ".elf")
target_include_directories(game PRIVATE ../sdk)
target_compile_features(game PRIVATE c_std_11)
set(cpu -mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard)
target_compile_options(game PRIVATE ${cpu} -Os -g0 -Wall -Wextra -Werror
    -ffreestanding -fno-builtin -fno-unwind-tables -fno-asynchronous-unwind-tables
    -ffunction-sections -fdata-sections)
set(linker "${CMAKE_CURRENT_SOURCE_DIR}/../sdk/game.ld")
set_target_properties(game PROPERTIES LINK_DEPENDS "${linker}")
target_link_options(game PRIVATE ${cpu} -nostdlib -static
    "-T${linker}" -Wl,--gc-sections,-z,max-page-size=4
    "-Wl,-Map,${CMAKE_CURRENT_BINARY_DIR}/game.map")
set(SD_PACKAGE "${CMAKE_CURRENT_BINARY_DIR}/sd" CACHE PATH "Staging root (never the physical SD card)")
add_custom_target(demo-package ALL
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/package.py"
        "$<TARGET_FILE:game>" "${SD_PACKAGE}/games/runtime-demo"
    DEPENDS game VERBATIM)
