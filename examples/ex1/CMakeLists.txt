cmake_minimum_required(VERSION 3.23)
project(bytespool_examples CXX)

add_executable(bytespool_examples
    src/main.cpp   
)

target_link_libraries(bytespool_examples
    PRIVATE
        bytespool::bytespool
)

target_compile_features(bytespool_examples 
	PRIVATE cxx_std_23
)

