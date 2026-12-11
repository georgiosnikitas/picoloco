include(FetchContent)
include(GoogleTest)

FetchContent_Declare(googletest
    URL https://github.com/google/googletest/releases/download/v1.18.0/googletest-1.18.0.tar.gz
    URL_HASH SHA256=6e3191c1455468b3fc35a417fb565c1c5071aee1b7e7f85e30cf48a98d37d8b5
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

# Core and ports, exercised through host fakes.
add_executable(host_tests
    core/backoff_test.cpp
    core/boot_status_test.cpp
    core/command_queue_test.cpp
    core/command_test.cpp
    core/config_boot_test.cpp
    core/config_record_test.cpp
    core/fixed_string_test.cpp
    core/log_ring_test.cpp
    core/poller_test.cpp
    core/secret_test.cpp
    core/status_test.cpp
    core/time_sync_test.cpp
    core/token_manager_test.cpp
    core/upstream_channel_test.cpp
    core/upstream_outcomes_test.cpp
    core/upstream_scheduler_test.cpp
    core/wifi_supervisor_test.cpp
)
target_include_directories(host_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(host_tests PRIVATE picoloco_ports GTest::gtest_main)
gtest_discover_tests(host_tests)

# The compiled-config adapter, built once per generated header. Each variant
# is its own executable because both define CompiledConfigStore.
function(picoloco_add_compiled_config_test variant config define)
    set(config_dependency)
    if(EXISTS ${config})
        set(config_dependency ${config})
    endif()
    set(generated_dir ${CMAKE_CURRENT_BINARY_DIR}/generated_${variant})
    add_custom_command(
        OUTPUT ${generated_dir}/picoloco_config.h
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/gen_config.py
                --config ${config}
                --output ${generated_dir}/picoloco_config.h
        DEPENDS ${PROJECT_SOURCE_DIR}/tools/gen_config.py ${config_dependency}
        COMMENT "Generating ${variant} picoloco_config.h for tests"
        VERBATIM
    )
    set(target compiled_config_tests_${variant})
    add_executable(${target}
        adapters/compiled_config_store_test.cpp
        ${PROJECT_SOURCE_DIR}/src/adapters/store/compiled_config_store.cpp
        ${generated_dir}/picoloco_config.h
    )
    target_include_directories(${target} PRIVATE ${generated_dir})
    target_compile_definitions(${target} PRIVATE ${define})
    target_link_libraries(${target} PRIVATE picoloco_ports GTest::gtest_main)
    gtest_discover_tests(${target} TEST_PREFIX "${variant}.")
endfunction()

picoloco_add_compiled_config_test(empty
    ${CMAKE_CURRENT_BINARY_DIR}/nonexistent/config.local PICOLOCO_TEST_CONFIG_EMPTY)
picoloco_add_compiled_config_test(sample
    ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/config.local.sample PICOLOCO_TEST_CONFIG_SAMPLE)

# The flash config store over a fake 4 MB NOR flash; fakes/pico_sdk stands in
# for the Pico SDK flash headers.
add_executable(flash_config_store_test
    adapters/flash_config_store_test.cpp
    fakes/fake_flash.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/store/flash_config_store.cpp
)
target_include_directories(flash_config_store_test PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/fakes/pico_sdk
)
target_link_libraries(flash_config_store_test PRIVATE picoloco_ports GTest::gtest_main)
gtest_discover_tests(flash_config_store_test)

# The log adapter: the RAM log in every build, and stdout only with echo on.
add_executable(usb_log_test
    adapters/usb_log_test.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/platform/usb_log.cpp
)
target_include_directories(usb_log_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(usb_log_test PRIVATE picoloco_ports GTest::gtest_main)
gtest_discover_tests(usb_log_test)

# The portable half of the Wi-Fi adapter, driven with synthetic interface
# events. Mongoose declares the interface types only with its built-in TCP/IP
# stack, so this target builds Mongoose with it.
add_executable(wifi_link_events_test
    adapters/wifi_link_events_test.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/platform/usb_log.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/platform/wifi_link_events.cpp
    ${PROJECT_SOURCE_DIR}/third_party/mongoose/mongoose.c
)
target_include_directories(wifi_link_events_test PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/third_party/mongoose
)
target_compile_definitions(wifi_link_events_test PRIVATE MG_ENABLE_TCPIP=1)
target_link_libraries(wifi_link_events_test PRIVATE picoloco_ports GTest::gtest_main)
gtest_discover_tests(wifi_link_events_test)

# The SNTP adapter against a loopback fake server; no internet needed.
add_executable(sntp_clock_test
    adapters/sntp_clock_test.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/platform/sntp_clock.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/platform/usb_log.cpp
    ${PROJECT_SOURCE_DIR}/third_party/mongoose/mongoose.c
)
target_include_directories(sntp_clock_test PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/third_party/mongoose
)
target_link_libraries(sntp_clock_test PRIVATE picoloco_ports GTest::gtest_main)
gtest_discover_tests(sntp_clock_test)

# The upstream transport offline, against a loopback listener that never
# answers. The definitions mirror the TLS-relevant settings of
# src/adapters/mongoose_config.h, which the host build of Mongoose ignores.
add_executable(upstream_transport_test
    adapters/upstream_transport_test.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/spotify/upstream_transport.cpp
    ${PROJECT_SOURCE_DIR}/third_party/mongoose/mongoose.c
)
add_dependencies(upstream_transport_test picoloco_roots)
target_include_directories(upstream_transport_test PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/third_party/mongoose
    ${PICOLOCO_CERTS_DIR}
)
target_compile_definitions(upstream_transport_test PRIVATE
    MG_TLS=MG_TLS_BUILTIN
    MG_ENABLE_CHACHA20=0
    MG_IO_SIZE=2048
    MG_MAX_RECV_SIZE=20480
)
target_link_libraries(upstream_transport_test PRIVATE picoloco_ports GTest::gtest_main)
gtest_discover_tests(upstream_transport_test)

# The Spotify adapters: JSON text decoding, the bearer header, the token and
# player endpoints' requests and reply parsing against the fixtures in
# fixtures/spotify/, the dispatcher that sends, saves and logs, against a fake
# sender and a fake config writer, with the core poller and model, and the
# sender that records each request's outcome.
set(PICOLOCO_SPOTIFY_SOURCES
    ${PROJECT_SOURCE_DIR}/src/adapters/spotify/bearer_header.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/spotify/json_text.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/spotify/player_endpoint.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/spotify/recording_sender.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/spotify/token_endpoint.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/spotify/upstream_dispatcher.cpp
)
add_executable(spotify_upstream_test
    adapters/bearer_header_test.cpp
    adapters/json_text_test.cpp
    adapters/player_endpoint_test.cpp
    adapters/recording_sender_test.cpp
    adapters/token_endpoint_test.cpp
    adapters/upstream_dispatcher_test.cpp
    ${PICOLOCO_SPOTIFY_SOURCES}
    ${PROJECT_SOURCE_DIR}/src/adapters/platform/usb_log.cpp
    ${PROJECT_SOURCE_DIR}/third_party/mongoose/mongoose.c
)
target_include_directories(spotify_upstream_test PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/third_party/mongoose
)
target_compile_definitions(spotify_upstream_test PRIVATE
    PICOLOCO_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
)
target_link_libraries(spotify_upstream_test PRIVATE picoloco_ports GTest::gtest_main)
gtest_discover_tests(spotify_upstream_test)

# The console's HTTP surface over loopback: the snapshot printer, the packed
# console generated from web/, the connection cap, the diagnostics report,
# the hang route's absence outside a Debug build, and state reads end to end
# through the core poller and the dispatcher with a fake sender behind the
# recording sender.
set(PICOLOCO_CONSOLE_HTTP_SOURCES
    adapters/console_server_test.cpp
    adapters/state_json_test.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/http/console_server.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/http/diag_json.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/http/state_json.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/platform/usb_log.cpp
    ${PICOLOCO_SPOTIFY_SOURCES}
    ${PICOLOCO_WEB_FS}
    ${PROJECT_SOURCE_DIR}/third_party/mongoose/mongoose.c
)
add_executable(console_http_test ${PICOLOCO_CONSOLE_HTTP_SOURCES})
add_dependencies(console_http_test picoloco_web)
target_include_directories(console_http_test PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/third_party/mongoose
)
target_compile_definitions(console_http_test PRIVATE
    PICOLOCO_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
)
target_link_libraries(console_http_test PRIVATE picoloco_ports GTest::gtest_main)
gtest_discover_tests(console_http_test)

# The same, built as a Debug firmware is, with PICOLOCO_DEBUG_BUILD: only its
# tests of POST /api/debug/hang run, as debug.<test>.
add_executable(console_debug_http_test ${PICOLOCO_CONSOLE_HTTP_SOURCES})
add_dependencies(console_debug_http_test picoloco_web)
target_include_directories(console_debug_http_test PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/third_party/mongoose
)
target_compile_definitions(console_debug_http_test PRIVATE
    PICOLOCO_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
    PICOLOCO_DEBUG_BUILD
)
target_link_libraries(console_debug_http_test PRIVATE picoloco_ports GTest::gtest_main)
gtest_discover_tests(console_debug_http_test TEST_PREFIX "debug." TEST_FILTER "*DebugHang*")

# Live TLS to the Spotify hosts. Labelled `network`: only the host-network
# test preset runs it. The definitions mirror the TLS-relevant settings of
# src/adapters/mongoose_config.h, which the host build of Mongoose ignores.
add_executable(spotify_tls_live_test
    adapters/spotify_tls_live_test.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/platform/sntp_clock.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/platform/usb_log.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/spotify/upstream_transport.cpp
    ${PROJECT_SOURCE_DIR}/third_party/mongoose/mongoose.c
)
add_dependencies(spotify_tls_live_test picoloco_roots)
target_include_directories(spotify_tls_live_test PRIVATE
    ${PROJECT_SOURCE_DIR}/third_party/mongoose
    ${PICOLOCO_CERTS_DIR}
)
target_compile_definitions(spotify_tls_live_test PRIVATE
    MG_TLS=MG_TLS_BUILTIN
    MG_ENABLE_CHACHA20=0
    MG_IO_SIZE=2048
    MG_MAX_RECV_SIZE=20480
)
target_link_libraries(spotify_tls_live_test PRIVATE picoloco_ports GTest::gtest_main)
gtest_discover_tests(spotify_tls_live_test PROPERTIES LABELS network TIMEOUT 120)

# Python checks.
add_test(NAME layering
    COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tools/check_layering.py
            --root ${PROJECT_SOURCE_DIR}
            --compile-commands ${PROJECT_BINARY_DIR}/compile_commands.json
)
add_test(NAME gen_config
    COMMAND ${Python3_EXECUTABLE} -B -m unittest -v test_gen_config
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
)
set_tests_properties(gen_config PROPERTIES
    ENVIRONMENT "PICOLOCO_TEST_WORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/gen_config_work"
)
add_test(NAME check_layering
    COMMAND ${Python3_EXECUTABLE} -B -m unittest -v test_check_layering
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
)
set_tests_properties(check_layering PROPERTIES
    ENVIRONMENT "PICOLOCO_TEST_WORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/check_layering_work"
)
add_test(NAME check_flash_reserve
    COMMAND ${Python3_EXECUTABLE} -B -m unittest -v test_check_flash_reserve
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
)
set_tests_properties(check_flash_reserve PROPERTIES
    ENVIRONMENT "PICOLOCO_TEST_WORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/check_flash_reserve_work;PICOLOCO_CMAKE=${CMAKE_COMMAND}"
)
add_test(NAME check_no_lwip
    COMMAND ${Python3_EXECUTABLE} -B -m unittest -v test_check_no_lwip
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
)
set_tests_properties(check_no_lwip PROPERTIES
    ENVIRONMENT "PICOLOCO_TEST_WORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/check_no_lwip_work;PICOLOCO_CMAKE=${CMAKE_COMMAND}"
)
add_test(NAME check_firmware
    COMMAND ${Python3_EXECUTABLE} -B -m unittest -v test_check_firmware
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
)
set_tests_properties(check_firmware PROPERTIES
    ENVIRONMENT "PICOLOCO_TEST_WORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/check_firmware_work"
)
add_test(NAME verify_pico
    COMMAND ${Python3_EXECUTABLE} -B -m unittest -v test_verify_pico
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
)
set_tests_properties(verify_pico PROPERTIES
    ENVIRONMENT "PICOLOCO_TEST_WORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/verify_pico_work"
    TIMEOUT 120
)
add_test(NAME auth_helper
    COMMAND ${Python3_EXECUTABLE} -B -m unittest -v test_auth_helper
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
)
set_tests_properties(auth_helper PROPERTIES
    ENVIRONMENT "PICOLOCO_TEST_WORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/auth_helper_work"
    TIMEOUT 120
)
add_test(NAME tls_trust
    COMMAND ${Python3_EXECUTABLE} -B -m unittest -v test_tls_trust
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
)
set_tests_properties(tls_trust PROPERTIES
    ENVIRONMENT "PICOLOCO_TEST_WORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/tls_trust_work"
)
add_test(NAME pack_web
    COMMAND ${Python3_EXECUTABLE} -B -m unittest -v test_pack_web
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
)
set_tests_properties(pack_web PROPERTIES
    ENVIRONMENT "PICOLOCO_TEST_WORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/pack_web_work"
)
add_test(NAME flash
    COMMAND ${Python3_EXECUTABLE} -B -m unittest -v test_flash
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
)
set_tests_properties(flash PROPERTIES
    ENVIRONMENT "PICOLOCO_TEST_WORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/flash_work"
)
add_test(NAME check_release_guards
    COMMAND ${Python3_EXECUTABLE} -B -m unittest -v test_check_release
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
)
set_tests_properties(check_release_guards PROPERTIES
    ENVIRONMENT "PICOLOCO_TEST_WORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/release_guard_work"
)
add_test(NAME release_workflow_gate
    COMMAND ${Python3_EXECUTABLE} -B -m unittest -v test_release_workflow
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
)
add_test(NAME check_codeql_sarif
    COMMAND ${Python3_EXECUTABLE} -B -m unittest -v test_check_codeql_sarif
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
)
set_tests_properties(check_codeql_sarif PROPERTIES
    ENVIRONMENT "PICOLOCO_TEST_WORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/codeql_sarif_work"
)
add_test(NAME check_web_console_registration
    COMMAND ${Python3_EXECUTABLE} -B -m unittest -v test_check_web_console_registration
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
)

# The browser console's logic, with Node.js 18 or later when it is installed.
option(PICOLOCO_REQUIRE_WEB_CONSOLE_TEST
    "Fail configuration unless the browser-console test can be registered" OFF)
find_program(PICOLOCO_NODE node)
if(PICOLOCO_NODE)
    add_test(NAME web_console
        COMMAND ${PICOLOCO_NODE} --test ${CMAKE_CURRENT_SOURCE_DIR}/web/console_test.mjs
    )
    # The suite builds the served app.mjs bundle with pack_web into a work dir.
    set_tests_properties(web_console PROPERTIES ENVIRONMENT
        "PICOLOCO_PYTHON=${Python3_EXECUTABLE};PICOLOCO_TEST_WORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/web_console_work"
    )
elseif(PICOLOCO_REQUIRE_WEB_CONSOLE_TEST)
    message(FATAL_ERROR "Node.js is required to register the web_console release test")
else()
    message(STATUS "Node.js not found: the web_console test is skipped")
endif()
