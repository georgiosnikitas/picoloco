# Fails when the firmware link map mentions lwIP or mbedTLS (AD-1).
# Usage: cmake -DMAP_FILE=<path/to/picoloco.elf.map> -P check_no_lwip.cmake
if(NOT EXISTS "${MAP_FILE}")
    message(FATAL_ERROR "check_no_lwip: map file not found: ${MAP_FILE}")
endif()
file(STRINGS "${MAP_FILE}" matches REGEX "[Ll][Ww][Ii][Pp]|[Mm][Bb][Ee][Dd][Tt][Ll][Ss]")
if(matches)
    list(LENGTH matches count)
    list(GET matches 0 first)
    message(FATAL_ERROR "check_no_lwip: ${count} lwIP/mbedTLS reference(s) in ${MAP_FILE}, e.g. ${first}")
endif()
