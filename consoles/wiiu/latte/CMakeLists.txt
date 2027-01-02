# The GPU's shader programs, decoded and written as HLSL (tools/wiiu's ArkeyanLatteRecomp compiles it).
add_library(ArkeyanWiiuLatte STATIC program.cpp translate.cpp)
target_include_directories(ArkeyanWiiuLatte PUBLIC ${CMAKE_SOURCE_DIR}/runtime)
arkeyan_quality(ArkeyanWiiuLatte)

# Shaders assembled by hand are translated on the build machine; the test runs their Metal version as C++.
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR CMAKE_CROSSCOMPILING)
    return()
endif()
add_executable(ArkeyanLatteSampleGen latte_sample_gen.cpp)
target_link_libraries(ArkeyanLatteSampleGen PRIVATE ArkeyanWiiuLatte)
arkeyan_quality(ArkeyanLatteSampleGen)
set(SAMPLES ${CMAKE_CURRENT_BINARY_DIR}/samples/latte_samples.inc)
file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/samples)
add_custom_command(OUTPUT ${SAMPLES} COMMAND ArkeyanLatteSampleGen ${SAMPLES} DEPENDS ArkeyanLatteSampleGen
    COMMENT "Translating the invented Wii U shaders")
add_executable(ArkeyanLatteTest latte_test.cpp ${SAMPLES})
target_include_directories(ArkeyanLatteTest SYSTEM PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/samples) # generated: no warnings
target_compile_options(ArkeyanLatteTest PRIVATE -Wno-unknown-attributes -Wno-ignored-attributes)
target_link_libraries(ArkeyanLatteTest PRIVATE ArkeyanWiiuLatte)
arkeyan_add_tests(ArkeyanLatteTest)
