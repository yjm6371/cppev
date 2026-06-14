cmake_minimum_required(VERSION 3.14)

# -- Core event-loop library (Reactor) -------------------------------------------

file(GLOB_RECURSE CPPEV_EVENT_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
)

add_library(cppev_event ${CPPEV_EVENT_SOURCES})

target_include_directories(cppev_event
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_compile_features(cppev_event PUBLIC cxx_std_11)

# pthread is required on Linux for std::thread and related primitives.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Threads REQUIRED)
    target_link_libraries(cppev_event PUBLIC Threads::Threads)
endif()

# -- Install rules ---------------------------------------------------------------

install(TARGETS cppev_event
    EXPORT  cppevTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

install(DIRECTORY include/
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    FILES_MATCHING PATTERN "*.h"
)
