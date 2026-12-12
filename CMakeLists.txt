cmake_minimum_required(VERSION 3.23)
project(bytespool CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang|AppleClang")
    add_compile_options(
        -Wall
        -Wextra
        -Wpedantic
        -Wconversion
        -Wsign-conversion
        -Wshadow
    )
endif()

find_package(GTest REQUIRED)
find_package(benchmark REQUIRED)

add_library(bytespool_lib INTERFACE)
target_include_directories(bytespool_lib INTERFACE include)
target_compile_features(bytespool_lib INTERFACE cxx_std_23)
add_library(bytespool::bytespool ALIAS bytespool_lib)

add_subdirectory(examples)

enable_testing()
add_subdirectory(tests)

