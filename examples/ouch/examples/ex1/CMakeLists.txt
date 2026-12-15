cmake_minimum_required(VERSION 3.23)
project(bytespool_ouch_examples CXX)

add_executable(ouch_ex1
    src/main.cpp   
)

target_link_libraries(ouch_ex1
    PRIVATE
		bytespool::bytespool
        bytespool::ouch
)

target_compile_features(ouch_ex1 
	PRIVATE cxx_std_23
)

