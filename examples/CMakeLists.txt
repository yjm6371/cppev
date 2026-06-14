cmake_minimum_required(VERSION 3.14)

# Helper to register one example executable.
# Usage: add_example(<target> <source1> [source2 ...])
function(add_example target)
    add_executable(${target} ${ARGN})
    target_link_libraries(${target} PRIVATE cppev_framework)
    target_compile_features(${target} PRIVATE cxx_std_11)
    target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
endfunction()

# ---- Examples ---------------------------------------------------------------

add_example(stdin_echo      stdin_echo.cpp)
add_example(tcp_echo_server tcp_echo_server.cpp)
add_example(tcp_echo_client tcp_echo_client.cpp)
add_example(serial_echo     serial_echo.cpp)
add_example(http_server     http_server.cpp)

# curl_http requires cppev_ext_curl which is only built when libcurl is found.
if(TARGET cppev_ext_curl)
    add_executable(curl_http curl_http.cpp)
    target_link_libraries(curl_http PRIVATE cppev_ext_curl)
    target_compile_features(curl_http PRIVATE cxx_std_11)
    target_include_directories(curl_http PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
endif()

# llm_stream_demo requires cppev_ext_curl and cppev_ext_json.
if(TARGET cppev_ext_curl AND TARGET cppev_ext_json)
    add_executable(llm_stream_demo llm_stream_demo.cpp)
    target_link_libraries(llm_stream_demo PRIVATE cppev_ext_curl cppev_ext_json)
    target_compile_features(llm_stream_demo PRIVATE cxx_std_11)
    target_include_directories(llm_stream_demo PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
endif()

# mqtt_pub_sub requires cppev_ext_mqtt (libmosquitto).
if(TARGET cppev_ext_mqtt)
    add_executable(mqtt_pub_sub mqtt_pub_sub.cpp)
    target_link_libraries(mqtt_pub_sub PRIVATE cppev_ext_mqtt)
    target_compile_features(mqtt_pub_sub PRIVATE cxx_std_11)
    target_include_directories(mqtt_pub_sub PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
endif()

# tls_echo_server / tls_echo_client require cppev_ext_tls (OpenSSL).
if(TARGET cppev_ext_tls)
    add_executable(tls_echo_server tls_echo_server.cpp)
    target_link_libraries(tls_echo_server PRIVATE cppev_ext_tls)
    target_compile_features(tls_echo_server PRIVATE cxx_std_11)
    target_include_directories(tls_echo_server PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

    add_executable(tls_echo_client tls_echo_client.cpp)
    target_link_libraries(tls_echo_client PRIVATE cppev_ext_tls)
    target_compile_features(tls_echo_client PRIVATE cxx_std_11)
    target_include_directories(tls_echo_client PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
endif()
