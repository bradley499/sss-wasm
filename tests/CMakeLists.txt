find_package(GTest REQUIRED)
include(GoogleTest)
find_program(WAT2WASM_EXECUTABLE wat2wasm REQUIRED)

set(SSS_WASM_FIXTURE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/wasm_fixtures")
set(SSS_WASM_FIXTURE_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/fixtures")
file(MAKE_DIRECTORY "${SSS_WASM_FIXTURE_OUTPUT_DIR}")

set(SSS_WASM_FIXTURE_NAMES
    math_module
    console_and_memory_module
    concurrency_module
    environment_module
    trap_module
    native_import_module
    host_callback_module
    unresolved_import_module
    limits_module
)

set(SSS_WASM_FIXTURE_OUTPUTS)

foreach(FIXTURE_NAME IN LISTS SSS_WASM_FIXTURE_NAMES)
    set(FIXTURE_SOURCE "${SSS_WASM_FIXTURE_SOURCE_DIR}/${FIXTURE_NAME}.wat")
    set(FIXTURE_OUTPUT "${SSS_WASM_FIXTURE_OUTPUT_DIR}/${FIXTURE_NAME}.wasm")

    add_custom_command(
        OUTPUT "${FIXTURE_OUTPUT}"
        COMMAND "${WAT2WASM_EXECUTABLE}"
                "${FIXTURE_SOURCE}"
                -o "${FIXTURE_OUTPUT}"
        DEPENDS "${FIXTURE_SOURCE}"
        COMMENT "Compiling WebAssembly test fixture ${FIXTURE_NAME}.wasm"
        VERBATIM
    )

    list(APPEND SSS_WASM_FIXTURE_OUTPUTS "${FIXTURE_OUTPUT}")
endforeach()

add_custom_target(sss_wasm_fixtures ALL DEPENDS ${SSS_WASM_FIXTURE_OUTPUTS})

add_library(test_native_library SHARED native_fixtures/sample_library.cpp)

target_include_directories(test_native_library
    PRIVATE
        ${CMAKE_SOURCE_DIR}/include
)

target_compile_options(test_native_library
    PRIVATE
        -Wall
        -Wextra
        -Wpedantic
        -Wold-style-cast
        -Werror
)

add_executable(sss_wasm_tests runtime_tests.cpp)
add_dependencies(sss_wasm_tests sss_wasm_fixtures test_native_library)

target_link_libraries(sss_wasm_tests
    PRIVATE
        sss::wasm
        GTest::gtest_main
        Threads::Threads
)

target_compile_definitions(sss_wasm_tests
    PRIVATE
        SSS_WASM_FIXTURES_DIRECTORY="${SSS_WASM_FIXTURE_OUTPUT_DIR}"
        SSS_WASM_TEST_NATIVE_LIBRARY_PATH="$<TARGET_FILE:test_native_library>"
)

target_compile_options(sss_wasm_tests
    PRIVATE
        -Wall
        -Wextra
        -Wpedantic
        -Wold-style-cast
        -Werror
)

gtest_discover_tests(sss_wasm_tests)
