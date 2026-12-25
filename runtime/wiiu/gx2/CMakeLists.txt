# GX2, the console's graphics library: commands, state, draws, targets and the display (docs/runtime/wiiu/).
add_library(ArkeyanWiiuGx2 STATIC commands.cpp vertex_format.cpp state.cpp targets.cpp draw.cpp exports.cpp display.cpp
    capture.cpp)
target_include_directories(ArkeyanWiiuGx2 SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp/thirdparty/xxHash)
target_link_libraries(ArkeyanWiiuGx2 PUBLIC ArkeyanWiiuGuest ArkeyanWiiuSurface ArkeyanWiiuLatte ArkeyanRecompGpu)
arkeyan_quality(ArkeyanWiiuGx2)

add_executable(ArkeyanWiiuGx2Test gx2_test.cpp commands.cpp vertex_format.cpp)
target_include_directories(ArkeyanWiiuGx2Test PRIVATE ${CMAKE_SOURCE_DIR}/runtime)
target_include_directories(ArkeyanWiiuGx2Test SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/plume)
arkeyan_add_tests(ArkeyanWiiuGx2Test)
