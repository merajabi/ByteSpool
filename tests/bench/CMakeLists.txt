# find_package(benchmark CONFIG REQUIRED)
# We handle benchmark via root CMakeLists FetchContent

# if(NOT CMAKE_BUILD_TYPE MATCHES "^(Release|RelWithDebInfo)$" OR BYTESPOOL_SANITIZE)
# Guard against sanitizer or Debug benchmarks
if(CMAKE_BUILD_TYPE MATCHES "Debug" OR CMAKE_CXX_FLAGS MATCHES "sanitize")
    message(STATUS "Benchmarks disabled for Debug or Sanitized build.")
else()

	# Recorded in every result file. Captured at configure time: 
	# re-run CMake after committing, or the saved commit hash will be stale.
	execute_process(COMMAND git rev-parse HEAD
		            WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
		            OUTPUT_VARIABLE BYTESPOOL_GIT_COMMIT
		            OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
	execute_process(COMMAND git status --porcelain
		            WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}
		            OUTPUT_VARIABLE BYTESPOOL_GIT_STATUS
		            OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)

	if(BYTESPOOL_GIT_STATUS)
		set(BYTESPOOL_GIT_DIRTY "dirty")
	else()
		set(BYTESPOOL_GIT_DIRTY "clean")
	endif()

	add_executable(bytespool_bench
		src/main.cpp
		src/suite/AllocationCounter.cpp
		src/suite/Dataset.cpp
		src/suite/TempInputFile.cpp
		src/cases/ReaderCases.cpp
		src/cases/BaselineCases.cpp
		src/cases/FileCases.cpp
		src/reporting/RunContext.cpp
		src/reporting/ResultsOutput.cpp)

	target_include_directories(bytespool_bench PRIVATE src)

    target_link_libraries(bytespool_bench
        PRIVATE
            bytespool::bytespool
            benchmark::benchmark
            benchmark::benchmark_main
    )

    target_compile_features(bytespool_bench PRIVATE cxx_std_23)

	# Keep your existing BYTESPOOL_COMPILER / BYTESPOOL_CXX_FLAGS definitions as they are.
	target_compile_definitions(bytespool_bench 
		PRIVATE
			BYTESPOOL_BUILD_TYPE="${CMAKE_BUILD_TYPE}"
			BYTESPOOL_COMMIT="${BYTESPOOL_GIT_COMMIT}"
			BYTESPOOL_GIT_DIRTY="${BYTESPOOL_GIT_DIRTY}"
	)

    include(GoogleTest)
    add_test(NAME bytespool_bench_run COMMAND bytespool_bench --benchmark_min_time=0.01s --bytespool_no_save)
endif()





