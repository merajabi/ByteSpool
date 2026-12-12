function(expect_compile_failure name)
    set(source "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/src/${name}.cpp")
    # Re-run configure when this source changes, so the check participates in
    # incremental builds, not only on fresh configures.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")

    set(project_dir "${CMAKE_CURRENT_BINARY_DIR}/src/${name}")
    file(WRITE "${project_dir}/CMakeLists.txt"
"cmake_minimum_required(VERSION 3.20)
project(${name} LANGUAGES CXX)
add_library(compile_fail STATIC \"${source}\")
target_include_directories(compile_fail PRIVATE \"${PROJECT_SOURCE_DIR}/include\")
")

    # Project mode builds the static library: pure compilation, no link step,
    # so a source without main() is not mistaken for a compile failure.
    try_compile(compiled
        "${project_dir}/build"
        "${project_dir}"
        compile_fail
        CMAKE_FLAGS
            "-DCMAKE_CXX_STANDARD=23"
            "-DCMAKE_CXX_STANDARD_REQUIRED=ON"
            "-DCMAKE_CXX_EXTENSIONS=OFF"
        OUTPUT_VARIABLE compiler_output)

    if(compiled)
        message(FATAL_ERROR "Compile-fail test '${name}' unexpectedly compiled")
    endif()
endfunction()
expect_compile_failure(FixtureTest)
expect_compile_failure(EmptyLayout)
expect_compile_failure(DuplicateLayout)
expect_compile_failure(OffsetOverflow)
expect_compile_failure(ZeroLengthCharField)
expect_compile_failure(SignedLengthField)
expect_compile_failure(LengthOutsideHeader)
expect_compile_failure(FieldNotInLayout)
expect_compile_failure(DispatcherNonByteType)
