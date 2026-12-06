# Fails when the firmware link map mentions lwIP or mbedTLS (AD-1).
# Usage: cmake -DMAP_FILE=<path/to/picoloco.elf.map> -P check_no_lwip.cmake
#
# The Pico SDK's cyw43 driver builds no_lwip_fail(), the panic of its stubs,
# only without lwIP; an unoptimized (Debug) build keeps it as its own
# sections, so that name alone is not a reference.
if(NOT EXISTS "${MAP_FILE}")
    message(FATAL_ERROR "check_no_lwip: map file not found: ${MAP_FILE}")
endif()
set(pattern "[Ll][Ww][Ii][Pp]|[Mm][Bb][Ee][Dd][Tt][Ll][Ss]")
file(STRINGS "${MAP_FILE}" matches REGEX "${pattern}")
set(references)
foreach(line IN LISTS matches)
    string(REPLACE "no_lwip_fail" "" rest "${line}")
    if(rest MATCHES "${pattern}")
        list(APPEND references "${line}")
    endif()
endforeach()
if(references)
    list(LENGTH references count)
    list(GET references 0 first)
    message(FATAL_ERROR "check_no_lwip: ${count} lwIP/mbedTLS reference(s) in ${MAP_FILE}, e.g. ${first}")
endif()
