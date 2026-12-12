project(bytespool_ouch_tests CXX)

# Unit tests
add_executable(bytespool_ouch_tests
    src/OuchSplitterTest.cpp
    src/OuchStatsTest.cpp
)

target_link_libraries(bytespool_ouch_tests
    PRIVATE
		bytespool::bytespool
        bytespool::ouch
        GTest::gtest_main
)

target_compile_features(bytespool_ouch_tests PRIVATE cxx_std_23)

include(GoogleTest)
gtest_discover_tests(bytespool_ouch_tests)

#====================================================================

# Standalone smoke test
add_executable(bytespool_ouch_smoke
    src/OuchSmoke.cpp
)

target_link_libraries(bytespool_ouch_smoke
    PRIVATE
		bytespool::bytespool
        bytespool::ouch
)

target_compile_features(bytespool_ouch_smoke PRIVATE cxx_std_23)

add_test(
    NAME bytespool_ouch_smoke
    COMMAND bytespool_ouch_smoke
)
