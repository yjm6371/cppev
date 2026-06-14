cmake_minimum_required(VERSION 3.14)

find_package(GTest REQUIRED)


set(CPPEV_TEST_TARGETS
    test_ev_timestamp
    test_ev_timer_id
    test_ev_buffer
    test_ev_event_loop
    test_ev_event_loop_pool
    test_ev_channel
    test_ev_signal_handler
)

foreach(target ${CPPEV_TEST_TARGETS})
    add_executable(${target} ${target}.cpp)
    target_link_libraries(${target} PRIVATE cppev_event GTest::gtest_main)
    target_compile_features(${target} PRIVATE cxx_std_11)
    add_test(NAME ${target} COMMAND ${target})
endforeach()

if(TARGET cppev_ext_json)
    set(CPPEV_JSON_TEST_TARGETS
        test_ev_json
        test_ev_sse_parser
        test_ev_llm_json
    )
    foreach(target ${CPPEV_JSON_TEST_TARGETS})
        add_executable(${target} ${target}.cpp)
        target_link_libraries(${target} PRIVATE cppev_ext_json GTest::gtest_main)
        target_compile_features(${target} PRIVATE cxx_std_11)
        add_test(NAME ${target} COMMAND ${target})
    endforeach()
endif()
