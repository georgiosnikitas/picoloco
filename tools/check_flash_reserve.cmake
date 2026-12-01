# Fails when a loadable part of the firmware image reaches the reserved A/B
# config sectors at XIP_BASE + 0x3FD000 = 0x103FD000 (AD-8). It reads the
# ELF's PT_LOAD segments, which hold every loadable section: their load
# addresses and file sizes are what gets written to flash. Segments that load
# outside the XIP address space (RAM-only data) are ignored.
# Usage: cmake -DELF_FILE=<picoloco.elf> -DREADELF=<readelf> -P check_flash_reserve.cmake
if(NOT READELF)
    message(FATAL_ERROR "check_flash_reserve: READELF is not set")
endif()
if(NOT EXISTS "${ELF_FILE}")
    message(FATAL_ERROR "check_flash_reserve: ELF file not found: ${ELF_FILE}")
endif()

math(EXPR xip_start "0x10000000")
math(EXPR xip_end "0x20000000")
math(EXPR reserved_start "0x103FD000")

execute_process(
    COMMAND "${READELF}" --program-headers --wide "${ELF_FILE}"
    OUTPUT_VARIABLE program_headers
    ERROR_VARIABLE readelf_error
    RESULT_VARIABLE readelf_result
)
if(NOT readelf_result EQUAL 0)
    message(FATAL_ERROR "check_flash_reserve: ${READELF} failed on ${ELF_FILE}: ${readelf_error}")
endif()

# LOAD <offset> <virtual address> <load address> <file size> ...
set(hex "0x[0-9a-fA-F]+")
set(gap "[ \t]+")
set(load_re "LOAD${gap}${hex}${gap}${hex}${gap}(${hex})${gap}(${hex})")
string(REGEX MATCHALL "${load_re}" segments "${program_headers}")
if(NOT segments)
    message(FATAL_ERROR "check_flash_reserve: no LOAD segments in ${ELF_FILE}")
endif()

set(image_end ${xip_start})
set(flash_segments 0)
foreach(segment IN LISTS segments)
    string(REGEX MATCH "${load_re}" matched "${segment}")
    set(load_address ${CMAKE_MATCH_1})
    set(load_size ${CMAKE_MATCH_2})
    math(EXPR segment_start "${load_address}")
    math(EXPR segment_size "${load_size}")
    if(segment_size GREATER 0 AND segment_start GREATER_EQUAL xip_start AND segment_start LESS xip_end)
        math(EXPR flash_segments "${flash_segments} + 1")
        math(EXPR segment_end "${segment_start} + ${segment_size}")
        if(segment_end GREATER reserved_start)
            math(EXPR segment_end_hex "${segment_end}" OUTPUT_FORMAT HEXADECIMAL)
            message(FATAL_ERROR
                "check_flash_reserve: the LOAD segment at ${load_address} (${load_size} bytes) "
                "ends at ${segment_end_hex}, past the reserved config sectors at 0x103FD000")
        endif()
        if(segment_end GREATER image_end)
            set(image_end ${segment_end})
        endif()
    endif()
endforeach()
if(flash_segments EQUAL 0)
    message(FATAL_ERROR "check_flash_reserve: no LOAD segment of ${ELF_FILE} loads into flash")
endif()
math(EXPR image_end_hex "${image_end}" OUTPUT_FORMAT HEXADECIMAL)
message(STATUS "check_flash_reserve: the flash image ends at ${image_end_hex}, clear of the config sectors at 0x103FD000")
