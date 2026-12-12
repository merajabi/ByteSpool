cmake_minimum_required(VERSION 3.23)
project(bytespool_tests CXX)

include(GoogleTest)

add_executable(bytespool_unit_tests
    src/FieldTest.cpp   
    src/MessageViewTest.cpp  
    src/SmokeTest.cpp   
    src/StreamBufferTest.cpp  
    src/WireframeTest.cpp
    src/EndianTest.cpp            
    src/FramerTest.cpp  
    src/RefactorSmoke.cpp    
    src/SourceTest.cpp  
    src/StreamReaderTest.cpp
    src/DispatcherTest.cpp
)

target_link_libraries(bytespool_unit_tests
    PRIVATE
        bytespool::bytespool
        GTest::gtest
        GTest::gtest_main
)

target_compile_features(bytespool_unit_tests PRIVATE cxx_std_23)

#gtest_discover_tests(bytespool_unit_tests)
gtest_discover_tests(bytespool_unit_tests
    PROPERTIES ENVIRONMENT "GTEST_COLOR=yes"
    DISCOVERY_MODE PRE_TEST
)
