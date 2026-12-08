function(expect_compile_failure name)
    set(source "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/src/${name}.cpp")
    try_compile(compiled
        "${CMAKE_CURRENT_BINARY_DIR}/src/${name}"
        SOURCES "${source}"
        CMAKE_FLAGS
            "-DCMAKE_CXX_STANDARD=23"
            "-DCMAKE_CXX_STANDARD_REQUIRED=ON"
            "-DCMAKE_CXX_EXTENSIONS=OFF"
        COMPILE_DEFINITIONS "-I${PROJECT_SOURCE_DIR}/include"
        OUTPUT_VARIABLE compiler_output)

    if(compiled)
        message(FATAL_ERROR "Compile-fail test '${name}' unexpectedly compiled")
    endif()
endfunction()

expect_compile_failure(EmptyLayout)
expect_compile_failure(DuplicateLayout)
expect_compile_failure(OffsetOverflow)
expect_compile_failure(ZeroLengthCharField)
expect_compile_failure(SignedLengthField)
expect_compile_failure(LengthOutsideHeader)
expect_compile_failure(FieldNotInLayout)
