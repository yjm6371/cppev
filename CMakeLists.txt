cmake_minimum_required(VERSION 3.14)
project(cppev VERSION 0.1.0 LANGUAGES CXX C)

# -- compile_commands.json (used by clangd / IDE tooling) -----------------------
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# -- Language standard -----------------------------------------------------------
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# -- Compiler options ------------------------------------------------------------
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_compile_options(-Wall -Wextra -Wpedantic)

# Enable ASan + UBSan only on host builds; cross-compilation toolchains
# typically lack sanitizer runtime libraries.
option(CPPEV_ENABLE_SANITIZERS
    "Enable AddressSanitizer + UBSan (host Debug builds only)" ON)

if(CMAKE_BUILD_TYPE STREQUAL "Release")
    add_compile_options(-O2)
    add_definitions(-DNDEBUG)
elseif(CMAKE_BUILD_TYPE STREQUAL "Debug")
    add_compile_options(-g -O0)
    if(CPPEV_ENABLE_SANITIZERS AND NOT CMAKE_CROSSCOMPILING)
        add_compile_options(-fsanitize=address,undefined)
        add_link_options(-fsanitize=address,undefined)
    endif()
endif()

# -- Platform detection ----------------------------------------------------------
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_compile_definitions(CPPEV_PLATFORM_LINUX)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    add_compile_definitions(CPPEV_PLATFORM_MACOS)
elseif(WIN32)
    add_compile_definitions(CPPEV_PLATFORM_WINDOWS)
endif()

# -- Install rules (shared by event / framework / extensions) --------------------
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

# -- Core event-loop library -----------------------------------------------------
add_subdirectory(event)

# -- Tests -----------------------------------------------------------------------
option(CPPEV_BUILD_TESTS "Build tests" ON)

# GTest is available only on the host; disable tests automatically when
# cross-compiling to avoid a failed find_package(GTest REQUIRED).
if(CMAKE_CROSSCOMPILING)
    set(CPPEV_BUILD_TESTS OFF CACHE BOOL "" FORCE)
endif()

if(CPPEV_BUILD_TESTS)
    enable_testing()
endif()

# -- Framework -------------------------------------------------------------------
option(CPPEV_BUILD_FRAMEWORK "Build framework layer" ON)

if(CPPEV_BUILD_FRAMEWORK)
    add_subdirectory(framework)
endif()

# -- Extensions (optional, each extension checks for its own dependencies) -----
# Must come before examples so that TARGET cppev_ext_curl is defined when
# examples/CMakeLists.txt is processed.
option(CPPEV_BUILD_EXTENSIONS "Build optional extensions (e.g. ev_http_client)" ON)

if(CPPEV_BUILD_EXTENSIONS)
    if(CPPEV_BUILD_FRAMEWORK)
        add_subdirectory(extensions)
    else()
        message(WARNING
            "cppev: CPPEV_BUILD_EXTENSIONS requires CPPEV_BUILD_FRAMEWORK; "
            "extensions will not be built.")
    endif()
endif()

# -- Tests (after extensions so JSON tests can link cppev_ext_json) ------------
if(CPPEV_BUILD_TESTS)
    add_subdirectory(tests)
endif()

# -- Examples --------------------------------------------------------------------
option(CPPEV_BUILD_EXAMPLES "Build examples" ON)

if(CPPEV_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/cppevConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)

configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/cppevConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/cppevConfig.cmake"
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/cppev
)

install(EXPORT cppevTargets
    FILE      cppevTargets.cmake
    NAMESPACE cppev::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/cppev
)

install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/cppevConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/cppevConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/cppev
)
