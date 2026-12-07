cmake_minimum_required(VERSION 3.23)
project(bytespool_tests CXX)

include(GoogleTest)

add_executable(bytespool_unit_tests
    src/SmokeTest.cpp
    src/StreamReaderTest.cpp
    src/StreamBufferTest.cpp
    src/SourceTest.cpp
    src/FramerTest.cpp
    src/WireframeTest.cpp
)

target_link_libraries(bytespool_unit_tests
    PRIVATE
        bytespool::bytespool
        GTest::gtest
        GTest::gtest_main
)

target_compile_features(bytespool_unit_tests PRIVATE cxx_std_23)
target_include_directories(bytespool_unit_tests PRIVATE ../include)

gtest_discover_tests(bytespool_unit_tests)
