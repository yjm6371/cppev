cmake_minimum_required(VERSION 3.14)

# Shared include directory for all extension headers.
set(EXT_INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/include)
set(CJSON_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/cjson)

# Install one built extension target and its public headers.
function(cppev_install_extension target)
    install(TARGETS ${target}
        EXPORT  cppevTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    )
endfunction()

# ---------------------------------------------------------------------------
# cppev_ext_json — JSON / SSE / LLM helpers (vendored cJSON, no external dep)
# ---------------------------------------------------------------------------
message(STATUS "cppev: building ev_json (vendored cJSON)")
add_library(cppev_ext_json
    ${CJSON_DIR}/cJSON.c
    src/ev_json.cpp
    src/ev_sse_parser.cpp
    src/ev_llm_json.cpp)

target_include_directories(cppev_ext_json
    PUBLIC
        $<BUILD_INTERFACE:${EXT_INCLUDE_DIR}>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CJSON_DIR})

target_link_libraries(cppev_ext_json
    PUBLIC
        cppev_framework)

target_compile_features(cppev_ext_json PUBLIC cxx_std_11)

set_source_files_properties(${CJSON_DIR}/cJSON.c PROPERTIES LANGUAGE C)

cppev_install_extension(cppev_ext_json)
install(FILES
    ${EXT_INCLUDE_DIR}/ev_json.h
    ${EXT_INCLUDE_DIR}/ev_sse_parser.h
    ${EXT_INCLUDE_DIR}/ev_llm_json.h
    ${EXT_INCLUDE_DIR}/cppev_json.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

# ---------------------------------------------------------------------------
# cppev_ext_curl — async HTTP client (requires libcurl)
# ---------------------------------------------------------------------------
find_package(CURL QUIET)
if(CURL_FOUND)
    message(STATUS "cppev: libcurl ${CURL_VERSION_STRING} found, building ev_http_client")
    add_library(cppev_ext_curl
        src/ev_http_client.cpp)

    target_include_directories(cppev_ext_curl
        PUBLIC
            $<BUILD_INTERFACE:${EXT_INCLUDE_DIR}>
            $<INSTALL_INTERFACE:include>)

    target_link_libraries(cppev_ext_curl
        PUBLIC
            cppev_framework
            CURL::libcurl)

    target_compile_features(cppev_ext_curl PUBLIC cxx_std_11)

    cppev_install_extension(cppev_ext_curl)
    install(FILES
        ${EXT_INCLUDE_DIR}/ev_http_client.h
        ${EXT_INCLUDE_DIR}/cppev_curl.h
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
else()
    message(STATUS "cppev: libcurl not found, skipping ev_http_client")
endif()

# ---------------------------------------------------------------------------
# cppev_ext_tls — native TLS over TCP (requires OpenSSL)
# ---------------------------------------------------------------------------
find_package(OpenSSL QUIET)
if(OPENSSL_FOUND)
    message(STATUS "cppev: OpenSSL ${OPENSSL_VERSION} found, building ev_tls")
    add_library(cppev_ext_tls
        src/ev_tls_context.cpp
        src/ev_tls_connection.cpp
        src/ev_tls_acceptor.cpp
        src/ev_tls_connector.cpp)

    target_include_directories(cppev_ext_tls
        PUBLIC
            $<BUILD_INTERFACE:${EXT_INCLUDE_DIR}>
            $<INSTALL_INTERFACE:include>)

    target_link_libraries(cppev_ext_tls
        PUBLIC
            cppev_framework
            OpenSSL::SSL
            OpenSSL::Crypto)

    target_compile_features(cppev_ext_tls PUBLIC cxx_std_11)

    cppev_install_extension(cppev_ext_tls)
    install(FILES
        ${EXT_INCLUDE_DIR}/ev_tls_context.h
        ${EXT_INCLUDE_DIR}/ev_tls_connection.h
        ${EXT_INCLUDE_DIR}/ev_tls_acceptor.h
        ${EXT_INCLUDE_DIR}/ev_tls_connector.h
        ${EXT_INCLUDE_DIR}/cppev_tls.h
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
else()
    message(STATUS "cppev: OpenSSL not found, skipping ev_tls")
endif()

# ---------------------------------------------------------------------------
# cppev_ext_mqtt — MQTT client (requires libmosquitto)
# ---------------------------------------------------------------------------
# For cross-compilation, set MOSQUITTO_ROOT to the installation prefix of a
# pre-built libmosquitto targeting the embedded platform, e.g.:
#   cmake ... -DMOSQUITTO_ROOT=/opt/arm-mosquitto
# When CMAKE_SYSROOT is set the library is found automatically without this.
set(MOSQUITTO_ROOT "" CACHE PATH
    "Root of a pre-built libmosquitto for cross-compilation \
(e.g. /opt/arm-sysroot/usr)")

find_library(MOSQUITTO_LIB mosquitto
    HINTS ${MOSQUITTO_ROOT}/lib ${MOSQUITTO_ROOT})
find_path(MOSQUITTO_INCLUDE mosquitto.h
    HINTS ${MOSQUITTO_ROOT}/include ${MOSQUITTO_ROOT})
if(MOSQUITTO_LIB AND MOSQUITTO_INCLUDE)
    message(STATUS "cppev: libmosquitto found, building ev_mqtt_client")
    add_library(cppev_ext_mqtt
        src/ev_mqtt_client.cpp)

    target_include_directories(cppev_ext_mqtt
        PUBLIC
            $<BUILD_INTERFACE:${EXT_INCLUDE_DIR}>
            $<INSTALL_INTERFACE:include>)

    target_link_libraries(cppev_ext_mqtt
        PUBLIC
            cppev_framework
            mosquitto)

    target_compile_features(cppev_ext_mqtt PUBLIC cxx_std_11)

    cppev_install_extension(cppev_ext_mqtt)
    install(FILES
        ${EXT_INCLUDE_DIR}/ev_mqtt_client.h
        ${EXT_INCLUDE_DIR}/cppev_mqtt.h
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
else()
    message(STATUS "cppev: libmosquitto not found, skipping ev_mqtt_client")
endif()
