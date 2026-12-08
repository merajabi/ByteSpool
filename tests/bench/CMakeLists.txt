# find_package(benchmark CONFIG REQUIRED)
# We handle benchmark via root CMakeLists FetchContent

add_executable(bytespool_bench
    ArrayAllocationCounter.cpp
    bench_reader.cpp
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
