# Global operator new replacement is isolated in a separate executable.
add_executable(bytespool_allocation_tests
    src/AllocationBoundsTest.cpp
    "${PROJECT_SOURCE_DIR}/tests/bench/src/suite/AllocationCounter.cpp"
)
target_include_directories(bytespool_allocation_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/tests/bench/src")

target_link_libraries(bytespool_allocation_tests
    PRIVATE
        bytespool::bytespool
        GTest::gtest_main
)
target_compile_features(bytespool_allocation_tests PRIVATE cxx_std_23)
gtest_discover_tests(bytespool_allocation_tests DISCOVERY_MODE PRE_TEST)
