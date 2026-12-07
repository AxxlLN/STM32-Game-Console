# STM32CubeH7 v1.13.0 leaves some SD waits at 0xFFFFFFFF ms.
# Keep changes in generated sources so the shared SDK remains untouched.
function(console_sd_sources hal output)
    set(sd "${hal}/Src/stm32h7xx_hal_sd.c")
    set(ll "${hal}/Src/stm32h7xx_ll_sdmmc.c")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${sd}" "${ll}")
    file(READ "${sd}" source)
    set(retry "while ((count < SDMMC_MAX_VOLT_TRIAL) && (validvoltage == 0U))")
    string(FIND "${source}" "${retry}" found)
    if(found EQUAL -1)
        message(FATAL_ERROR "Unrecognized STM32CubeH7 SD initialization loop. Use v1.13.0.")
    endif()
    string(REPLACE "${retry}" "uint32_t card_ready_start = HAL_GetTick();\n  ${retry}"
        source "${source}")
    string(REPLACE "${retry}\n  {" "${retry}\n  {\n    if ((HAL_GetTick() - card_ready_start) >= 1100U)\n    {\n      return HAL_SD_ERROR_TIMEOUT;\n    }"
        source "${source}")
    set(directory "${CMAKE_CURRENT_BINARY_DIR}/sdk")
    file(CONFIGURE OUTPUT "${directory}/stm32h7xx_hal_sd.c" CONTENT "${source}" @ONLY)
    configure_file("${ll}" "${directory}/stm32h7xx_ll_sdmmc.c" COPYONLY)
    set(sources "${directory}/stm32h7xx_hal_sd.c" "${directory}/stm32h7xx_ll_sdmmc.c")
    set_source_files_properties(${sources} PROPERTIES COMPILE_OPTIONS
        "-Wno-error;-include;${CMAKE_CURRENT_FUNCTION_LIST_DIR}/sd_hal_limits.h")
    set(${output} "${sources}" PARENT_SCOPE)
endfunction()
