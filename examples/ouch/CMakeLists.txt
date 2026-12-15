
add_library(bytespool_ouch INTERFACE)

target_include_directories(bytespool_ouch
    INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${PROJECT_SOURCE_DIR}/include
)

target_link_libraries(bytespool_ouch 
	INTERFACE bytespool::bytespool
)

target_compile_features(bytespool_ouch 
	INTERFACE cxx_std_23
)

add_library(bytespool::ouch ALIAS bytespool_ouch)

add_subdirectory(examples)

enable_testing()
add_subdirectory(tests)

