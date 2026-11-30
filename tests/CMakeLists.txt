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
    core/boot_status_test.cpp
    core/secret_test.cpp
    core/status_test.cpp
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
add_test(NAME auth_helper
    COMMAND ${Python3_EXECUTABLE} -B -m unittest -v test_auth_helper
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/tools
)
set_tests_properties(auth_helper PROPERTIES
    ENVIRONMENT "PICOLOCO_TEST_WORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/auth_helper_work"
    TIMEOUT 120
)
