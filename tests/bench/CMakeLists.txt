# find_package(benchmark CONFIG REQUIRED)
# We handle benchmark via root CMakeLists FetchContent

# Guard against sanitizer or Debug benchmarks
if(CMAKE_BUILD_TYPE MATCHES "Debug" OR CMAKE_CXX_FLAGS MATCHES "sanitize")
    message(STATUS "Benchmarks disabled for Debug or Sanitized build.")
else()
    add_executable(bytespool_bench
        src/ArrayAllocationCounter.cpp
        src/bench_reader.cpp
    )

    target_link_libraries(bytespool_bench
        PRIVATE
            bytespool::bytespool
            benchmark::benchmark
            benchmark::benchmark_main
    )

    target_compile_features(bytespool_bench PRIVATE cxx_std_23)

    include(GoogleTest)
    add_test(NAME bytespool_bench_run COMMAND bytespool_bench --benchmark_min_time=0.01)
endif()
