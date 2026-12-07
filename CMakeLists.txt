cmake_minimum_required(VERSION 3.23)
project(bytespool CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(GTest)
find_package(benchmark)

add_library(bytespool_lib INTERFACE)
target_include_directories(bytespool_lib INTERFACE include)
target_compile_features(bytespool_lib INTERFACE cxx_std_23)
add_library(bytespool::bytespool ALIAS bytespool_lib)

#target_link_libraries(... gtest::gtest benchmark::benchmark_main)

enable_testing()
add_subdirectory(tests)
