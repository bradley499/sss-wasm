cmake_minimum_required(VERSION 3.28)

if (NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Choose the build type." FORCE)
endif()

set(PROJECT_NAME sss-wasm)
project(${PROJECT_NAME}
        LANGUAGES C CXX
        VERSION 0.4.0
        DESCRIPTION "A simplified WebAssembly runtime")

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(LIBRARY_NAME ${PROJECT_NAME}_library)

set(CMAKE_INSTALL_RPATH "")
set(CMAKE_INSTALL_RPATH_USE_LINK_PATH FALSE)
set(CMAKE_SKIP_RPATH FALSE)
set(CMAKE_SKIP_BUILD_RPATH FALSE)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

find_package(Threads REQUIRED)
find_package(yaml-cpp REQUIRED)

include(FetchContent)

set(WAMR_BUILD_PLATFORM "linux")
set(WAMR_BUILD_INTERP 1)
set(WAMR_BUILD_FAST_INTERP 1)
set(WAMR_BUILD_JIT 0)
set(WAMR_BUILD_LAZY_JIT 0)
set(WAMR_BUILD_AOT 1)
set(WAMR_BUILD_GC 0)
set(WAMR_BUILD_LIBC_BUILTIN 1)
set(WAMR_BUILD_LIBC_WASI 0)
set(WAMR_BUILD_LIBC_UVWASI 0)
set(WAMR_BUILD_LIBC_EMCC 0)
set(WAMR_BUILD_LIB_PTHREAD 0)
set(WAMR_BUILD_LIB_WASI_THREADS 0)
set(WAMR_BUILD_THREAD_MGR 1)
set(WAMR_BUILD_SIMD 1)
set(WAMR_BUILD_MULTI_MODULE 0)
set(WAMR_BUILD_MEMORY64 0)
set(WAMR_BUILD_SHARED_MEMORY 0)
set(WAMR_BUILD_BULK_MEMORY 1)
set(WAMR_BUILD_TAIL_CALL 1)
set(WAMR_BUILD_STATIC 1)
set(WAMR_BUILD_SHARED 0)
set(WAMR_BH_VPRINTF sss_wasm_vprintf)

if (DEFINED WAMR_BUILD_TARGET)
    set(SSS_WASM_FAST_JIT_TARGET "${WAMR_BUILD_TARGET}")
else()
    set(SSS_WASM_FAST_JIT_TARGET "${CMAKE_SYSTEM_PROCESSOR}")
endif()

set(SSS_WASM_FAST_JIT_SUPPORTED FALSE)
if (NOT WAMR_BUILD_PLATFORM STREQUAL "windows")
    if (DEFINED WAMR_BUILD_TARGET)
        if (WAMR_BUILD_TARGET STREQUAL "X86_64" OR WAMR_BUILD_TARGET STREQUAL "AMD_64")
            set(SSS_WASM_FAST_JIT_SUPPORTED TRUE)
        endif()
    elseif (CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$" AND CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(SSS_WASM_FAST_JIT_SUPPORTED TRUE)
    endif()
endif()

if (SSS_WASM_FAST_JIT_SUPPORTED)
    set(WAMR_BUILD_FAST_JIT 1)
else()
    set(WAMR_BUILD_FAST_JIT 0)
    message(WARNING "${PROJECT_NAME}: WAMR_BUILD_FAST_JIT is not supported for target '${SSS_WASM_FAST_JIT_TARGET}' on platform '${WAMR_BUILD_PLATFORM}'; disabling Fast JIT and falling back to interpreter mode")
endif()

FetchContent_Declare(
    iwasm
    GIT_REPOSITORY "https://github.com/wasm-micro-runtime/wasm-micro-runtime.git"
    GIT_TAG "WAMR-2.4.6"
    GIT_SHALLOW TRUE
    GIT_PROGRESS TRUE
    EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(iwasm)

set(SOURCES src/execution_watchdog.cpp
            src/host_function_registry.cpp
            src/module.cpp
            src/runtime.cpp
            src/wasm.cpp)

option(SSS_WASM_BUILD_AS_SHARED_LIBRARY "Build as shared library" OFF)
option(SSS_WASM_BUILD_AS_STATIC_LIBRARY "Build as static library" OFF)

if (SSS_WASM_BUILD_AS_SHARED_LIBRARY AND SSS_WASM_BUILD_AS_STATIC_LIBRARY)
    message(FATAL_ERROR "${PROJECT_NAME}: Enable either SSS_WASM_BUILD_AS_SHARED_LIBRARY or SSS_WASM_BUILD_AS_STATIC_LIBRARY, not both")
endif()

if (NOT(SSS_WASM_BUILD_AS_SHARED_LIBRARY OR SSS_WASM_BUILD_AS_STATIC_LIBRARY))
    set(SSS_WASM_BUILD_AS_SHARED_LIBRARY ON)
    message("-- ${PROJECT_NAME}: No library type was defined so defaulting to a shared library")
endif()

if (SSS_WASM_BUILD_AS_SHARED_LIBRARY)
    message("-- ${PROJECT_NAME}: Building ${PROJECT_NAME} as a shared library")
    add_library(${LIBRARY_NAME} SHARED ${SOURCES})
    target_link_options(${LIBRARY_NAME} PRIVATE -Wl,--exclude-libs,ALL)
elseif (SSS_WASM_BUILD_AS_STATIC_LIBRARY)
    message("-- ${PROJECT_NAME}: Building ${PROJECT_NAME} as a static library")
    add_library(${LIBRARY_NAME} STATIC ${SOURCES})
    file(GENERATE
         OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/merge_static.mri"
         CONTENT "CREATE $<TARGET_FILE:${LIBRARY_NAME}>.merged\nADDLIB $<TARGET_FILE:${LIBRARY_NAME}>\nADDLIB $<TARGET_FILE:vmlib>\nSAVE\nEND\n"
    )
    add_custom_command(
        TARGET ${LIBRARY_NAME}
        POST_BUILD
        COMMAND "${CMAKE_AR}" -M < "${CMAKE_CURRENT_BINARY_DIR}/merge_static.mri"
        COMMAND "${CMAKE_COMMAND}" -E rename "$<TARGET_FILE:${LIBRARY_NAME}>.merged" "$<TARGET_FILE:${LIBRARY_NAME}>"
        COMMAND "${CMAKE_RANLIB}" "$<TARGET_FILE:${LIBRARY_NAME}>"
        COMMENT "Bundling static runtime archive into $<TARGET_FILE_NAME:${LIBRARY_NAME}>"
    )
else()
    message(FATAL_ERROR "${PROJECT_NAME}: Nothing is configured to be built")
endif()

add_library(sss::wasm ALIAS ${LIBRARY_NAME})

set_target_properties(${LIBRARY_NAME} PROPERTIES
                      OUTPUT_NAME ${PROJECT_NAME}
                      EXPORT_NAME wasm
                      VERSION ${PROJECT_VERSION}
                      SOVERSION ${PROJECT_VERSION_MAJOR}
                      CXX_VISIBILITY_PRESET hidden
                      C_VISIBILITY_PRESET hidden
                      VISIBILITY_INLINES_HIDDEN ON
)

target_include_directories(${LIBRARY_NAME} PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

target_include_directories(${LIBRARY_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_include_directories(${LIBRARY_NAME} SYSTEM PRIVATE
    ${iwasm_SOURCE_DIR}/core/iwasm/include
)

target_link_libraries(${LIBRARY_NAME} PRIVATE
    $<BUILD_INTERFACE:vmlib>
    yaml-cpp::yaml-cpp
    ${CMAKE_DL_LIBS}
    Threads::Threads
)

target_compile_features(${LIBRARY_NAME} PUBLIC cxx_std_17)
target_compile_options(${LIBRARY_NAME} PRIVATE
    -Wall
    -Wextra
    -Wpedantic
    -Wold-style-cast
    -Werror
)

option(SSS_WASM_BUILD_TESTS "Build unit tests" ON)
if (SSS_WASM_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

install(TARGETS ${LIBRARY_NAME}
        EXPORT SSS_WASM_TARGETS
        DESTINATION ${CMAKE_INSTALL_LIBDIR}
)

install(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/include/sss
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
)

install(EXPORT SSS_WASM_TARGETS
        FILE ${PROJECT_NAME}Targets.cmake
        NAMESPACE sss::
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/${PROJECT_NAME}
)

if (SSS_WASM_BUILD_AS_STATIC_LIBRARY)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}Config.cmake"
         "include(CMakeFindDependencyMacro)\nfind_dependency(Threads)\nfind_dependency(yaml-cpp)\ninclude(\"\${CMAKE_CURRENT_LIST_DIR}/${PROJECT_NAME}Targets.cmake\")\n")
else()
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}Config.cmake"
         "include(\"\${CMAKE_CURRENT_LIST_DIR}/${PROJECT_NAME}Targets.cmake\")\n")
endif()

write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}ConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}"
    COMPATIBILITY SameMajorVersion
)

install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}Config.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}ConfigVersion.cmake"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/${PROJECT_NAME}"
)

set(CPACK_GENERATOR "DEB")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_SECTION "libs")
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_PACKAGE_VENDOR "SSS")
set(CPACK_PACKAGE_CONTACT "Bradley Marshall")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY ${PROJECT_DESCRIPTION})
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
include(CPack)
