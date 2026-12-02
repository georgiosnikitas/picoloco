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
    core/config_boot_test.cpp
    core/config_record_test.cpp
    core/secret_test.cpp
    core/status_test.cpp
    core/time_sync_test.cpp
    core/token_manager_test.cpp
    core/upstream_channel_test.cpp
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

# The portable half of the Wi-Fi adapter, driven with synthetic interface
# events. Mongoose declares the interface types only with its built-in TCP/IP
# stack, so this target builds Mongoose with it.
add_executable(wifi_link_events_test
    adapters/wifi_link_events_test.cpp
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

# Token renewal: the token endpoint's request body and reply parsing against
# the fixtures in fixtures/spotify/, and the dispatcher that sends, saves and
# prints, against a fake sender and a fake config writer.
add_executable(spotify_renewal_test
    adapters/token_endpoint_test.cpp
    adapters/upstream_dispatcher_test.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/spotify/token_endpoint.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/spotify/upstream_dispatcher.cpp
    ${PROJECT_SOURCE_DIR}/third_party/mongoose/mongoose.c
)
target_include_directories(spotify_renewal_test PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/third_party/mongoose
)
target_compile_definitions(spotify_renewal_test PRIVATE
    PICOLOCO_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
)
target_link_libraries(spotify_renewal_test PRIVATE picoloco_ports GTest::gtest_main)
gtest_discover_tests(spotify_renewal_test)

# Live TLS to the Spotify hosts. Labelled `network`: only the host-network
# test preset runs it. The definitions mirror the TLS-relevant settings of
# src/adapters/mongoose_config.h, which the host build of Mongoose ignores.
add_executable(spotify_tls_live_test
    adapters/spotify_tls_live_test.cpp
    ${PROJECT_SOURCE_DIR}/src/adapters/platform/sntp_clock.cpp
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
