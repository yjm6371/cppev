cmake_minimum_required(VERSION 3.14)

file(GLOB FRAMEWORK_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")

add_library(cppev_framework ${FRAMEWORK_SOURCES})

target_include_directories(cppev_framework
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(cppev_framework PUBLIC cppev_event)
target_compile_features(cppev_framework PUBLIC cxx_std_11)

install(TARGETS cppev_framework
    EXPORT  cppevTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

install(DIRECTORY include/
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    FILES_MATCHING PATTERN "*.h"
)
