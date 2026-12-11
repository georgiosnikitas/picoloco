cmake_minimum_required(VERSION 4.3)

option(PICOLOCO_HOST "Build the host test suite instead of the Pico 2 W firmware" OFF)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT PICOLOCO_HOST)
    # Pico SDK 2.3.1 relies on CMAKE_<LANG>_LINK_FLAGS applying to executables
    # only (it adds -nostdlib there for try_compile). CMake 4.3's NEW behavior
    # breaks the toolchain's compiler check, so keep the OLD behavior.
    cmake_policy(SET CMP0210 OLD)

    # == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
    if(WIN32)
        set(USERHOME $ENV{USERPROFILE})
    else()
        set(USERHOME $ENV{HOME})
    endif()
    set(sdkVersion 2.3.1)
    set(toolchainVersion 15_2_Rel1)
    set(picotoolVersion 2.3.1)
    set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
    if (EXISTS ${picoVscode})
        include(${picoVscode})
    endif()
    # ====================================================================================
    set(PICO_BOARD pico2_w CACHE STRING "Board type")
    set(PICO_PLATFORM rp2350-arm-s CACHE STRING "Pico Platform")

    include(pico_sdk_import.cmake)

    project(picoloco C CXX ASM)
    pico_sdk_init()

    if(NOT CMAKE_CXX_COMPILER_VERSION VERSION_EQUAL "15.2.1")
        message(FATAL_ERROR
            "picoloco requires Arm GNU Toolchain 15.2.Rel1 (g++ 15.2.1); found ${CMAKE_CXX_COMPILER_VERSION}")
    endif()
    if(NOT PICO_SDK_VERSION_STRING STREQUAL "2.3.1")
        message(FATAL_ERROR "picoloco requires Pico SDK 2.3.1; found ${PICO_SDK_VERSION_STRING}")
    endif()
else()
    project(picoloco C CXX)
endif()

find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)

# Pure core: C++ standard headers only, no exceptions or RTTI, in both builds.
add_library(picoloco_core STATIC
    src/core/backoff.cpp
    src/core/boot_status.cpp
    src/core/command.cpp
    src/core/command_queue.cpp
    src/core/config_boot.cpp
    src/core/config_record.cpp
    src/core/log_ring.cpp
    src/core/playback_model.cpp
    src/core/poller.cpp
    src/core/status.cpp
    src/core/time_sync.cpp
    src/core/token_manager.cpp
    src/core/upstream_channel.cpp
    src/core/upstream_outcomes.cpp
    src/core/upstream_scheduler.cpp
    src/core/wifi_supervisor.cpp
)
target_include_directories(picoloco_core PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_compile_options(picoloco_core PRIVATE -fno-exceptions -fno-rtti)

add_library(picoloco_ports INTERFACE)
target_link_libraries(picoloco_ports INTERFACE picoloco_core)

# Build-dir-only configuration header (AD-6). Always runs; rewrites only on change.
set(PICOLOCO_GENERATED_DIR ${CMAKE_BINARY_DIR}/generated)
add_custom_target(picoloco_config ALL
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/gen_config.py
            --config ${CMAKE_SOURCE_DIR}/config.local
            --output ${PICOLOCO_GENERATED_DIR}/picoloco_config.h
    BYPRODUCTS ${PICOLOCO_GENERATED_DIR}/picoloco_config.h
    COMMENT "Generating picoloco_config.h"
    VERBATIM
)

# Build-dir-only TLS trust bundle header (AD-7): the CERTIFICATE blocks of
# certs/roots.pem, regenerated when the bundle or its generator changes.
set(PICOLOCO_CERTS_DIR ${CMAKE_BINARY_DIR}/generated_certs)
set(PICOLOCO_ROOTS_HEADER ${PICOLOCO_CERTS_DIR}/picoloco_roots.h)
add_custom_command(
    OUTPUT ${PICOLOCO_ROOTS_HEADER}
    COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tools/gen_roots.py
            --pem ${CMAKE_SOURCE_DIR}/certs/roots.pem
            --output ${PICOLOCO_ROOTS_HEADER}
    DEPENDS ${CMAKE_SOURCE_DIR}/tools/gen_roots.py
            ${CMAKE_SOURCE_DIR}/tools/gen_config.py
            ${CMAKE_SOURCE_DIR}/certs/roots.pem
    COMMENT "Generating picoloco_roots.h"
    VERBATIM
)
add_custom_target(picoloco_roots ALL DEPENDS ${PICOLOCO_ROOTS_HEADER})

# Build-dir-only packed console (AD-9): every file in web/, with app.mjs a
# bundle of itself and the modules it imports (not packed on their own),
# gzipped into one Mongoose packed-FS C file, regenerated when web/ or its generator changes.
set(PICOLOCO_WEB_DIR ${CMAKE_BINARY_DIR}/generated_web)
set(PICOLOCO_WEB_FS ${PICOLOCO_WEB_DIR}/picoloco_web_fs.c)
file(GLOB_RECURSE PICOLOCO_WEB_SOURCES CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/web/*)
add_custom_command(
    OUTPUT ${PICOLOCO_WEB_FS}
    COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tools/pack_web.py
            --web ${CMAKE_SOURCE_DIR}/web
            --output ${PICOLOCO_WEB_FS}
    DEPENDS ${CMAKE_SOURCE_DIR}/tools/pack_web.py
            ${CMAKE_SOURCE_DIR}/tools/gen_config.py
            ${PICOLOCO_WEB_SOURCES}
    COMMENT "Packing the web console"
    VERBATIM
)
add_custom_target(picoloco_web ALL DEPENDS ${PICOLOCO_WEB_FS})

if(NOT PICOLOCO_HOST)
    add_executable(picoloco
        src/app/main.cpp
        src/adapters/http/console_server.cpp
        src/adapters/http/diag_json.cpp
        src/adapters/http/state_json.cpp
        src/adapters/platform/chip_diagnostics.cpp
        src/adapters/platform/sntp_clock.cpp
        src/adapters/platform/usb_log.cpp
        src/adapters/platform/wifi_link.cpp
        src/adapters/platform/wifi_link_events.cpp
        src/adapters/spotify/bearer_header.cpp
        src/adapters/spotify/json_text.cpp
        src/adapters/spotify/player_endpoint.cpp
        src/adapters/spotify/recording_sender.cpp
        src/adapters/spotify/token_endpoint.cpp
        src/adapters/spotify/upstream_dispatcher.cpp
        src/adapters/spotify/upstream_transport.cpp
        src/adapters/store/compiled_config_store.cpp
        src/adapters/store/flash_config_store.cpp
        third_party/mongoose/mongoose.c
        ${PICOLOCO_WEB_FS}
    )
    add_dependencies(picoloco picoloco_config picoloco_roots picoloco_web)
    target_include_directories(picoloco PRIVATE
        ${CMAKE_SOURCE_DIR}/src
        ${CMAKE_SOURCE_DIR}/src/adapters
        ${CMAKE_SOURCE_DIR}/third_party/mongoose
    )
    # Only the compiled-config adapter may see the generated config header,
    # and only the upstream transport may see the trust bundle.
    set_source_files_properties(src/adapters/store/compiled_config_store.cpp
        PROPERTIES INCLUDE_DIRECTORIES ${PICOLOCO_GENERATED_DIR})
    set_source_files_properties(src/adapters/spotify/upstream_transport.cpp
        PROPERTIES INCLUDE_DIRECTORIES ${PICOLOCO_CERTS_DIR})
    target_compile_options(picoloco PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions -fno-rtti>)
    # Only a Debug build prints the log on USB serial (AD-12), so any other
    # build also silences the cyw43 Wi-Fi driver's own printf warnings.
    target_compile_definitions(picoloco PRIVATE
        $<$<CONFIG:Debug>:PICOLOCO_DEBUG_BUILD>
        $<$<NOT:$<CONFIG:Debug>>:PICO_CYW43_LOGGING_ENABLED=0>
    )
    target_link_libraries(picoloco PRIVATE
        picoloco_core
        picoloco_ports
        pico_stdlib
        pico_cyw43_driver
        pico_cyw43_arch_none
        pico_rand
        hardware_flash
        pico_flash
    )
    pico_enable_stdio_usb(picoloco 1)
    pico_enable_stdio_uart(picoloco 0)
    # The two flash sectors before the last one hold the A/B config records,
    # and the last one stays free for the RP2350-E10 block in every UF2 (AD-8).
    # Registered before pico_add_extra_outputs so that an overlapping image
    # gets no UF2.
    add_custom_command(TARGET picoloco POST_BUILD
        COMMAND ${CMAKE_COMMAND} -DELF_FILE=$<TARGET_FILE:picoloco>
                -DREADELF=${CMAKE_READELF}
                -P ${CMAKE_SOURCE_DIR}/tools/check_flash_reserve.cmake
        COMMENT "Checking that the flash image stays clear of the config sectors"
        VERBATIM
    )
    # The budgets (NFR-1, AD-10, AD-11): the image, packed console included,
    # within 2 MiB of flash; static RAM within 400 KiB; every C++ file built
    # without exceptions or RTTI; no PicoLoco object (under .dir/src/) that
    # references an allocator; and POST /api/debug/hang in a Debug build
    # only. Also registered before pico_add_extra_outputs, so that an image
    # that breaks one gets no UF2.
    add_custom_command(TARGET picoloco POST_BUILD
        COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_SOURCE_DIR}/tools/check_firmware.py
                --elf $<TARGET_FILE:picoloco>
                --readelf ${CMAKE_READELF}
                --nm ${CMAKE_NM}
                --compile-commands ${CMAKE_BINARY_DIR}/compile_commands.json
                --build-type=$<CONFIG>
                --objects $<TARGET_OBJECTS:picoloco> $<TARGET_OBJECTS:picoloco_core>
        COMMENT "Checking the firmware's flash, RAM, build-flag and allocation budgets"
        COMMAND_EXPAND_LISTS
        VERBATIM
    )
    pico_add_extra_outputs(picoloco)
    add_custom_command(TARGET picoloco POST_BUILD
        COMMAND ${CMAKE_COMMAND} -DMAP_FILE=$<TARGET_FILE_DIR:picoloco>/picoloco.elf.map
                -P ${CMAKE_SOURCE_DIR}/tools/check_no_lwip.cmake
        COMMENT "Checking the link map for lwIP and mbedTLS"
        VERBATIM
    )
    # The post-build checks run only when the firmware links, so editing one
    # relinks it: a changed check always runs again, rather than being
    # skipped by an ELF that is already up to date.
    set_property(TARGET picoloco APPEND PROPERTY LINK_DEPENDS
        ${CMAKE_SOURCE_DIR}/tools/check_flash_reserve.cmake
        ${CMAKE_SOURCE_DIR}/tools/check_firmware.py
        ${CMAKE_SOURCE_DIR}/tools/check_no_lwip.cmake
    )

    # cyw43_driver always lists the CYW43 lwIP glue. pico_cyw43_arch_none builds
    # it with CYW43_LWIP=0, so it is empty; drop it to keep lwIP out of the
    # link entirely (AD-1).
    get_target_property(cyw43_driver_sources cyw43_driver INTERFACE_SOURCES)
    list(FILTER cyw43_driver_sources EXCLUDE REGEX "/cyw43_lwip\\.c$")
    set_target_properties(cyw43_driver PROPERTIES INTERFACE_SOURCES "${cyw43_driver_sources}")
else()
    enable_testing()
    add_subdirectory(tests)
endif()
