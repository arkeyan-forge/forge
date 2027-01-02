# The console GPU's surfaces: sizes, tiling, formats, and the guest's textures on the host.
# host/{texture_pack,dds}.cpp: the HD texture packs, which this library alone reads on this host.
add_library(ArkeyanWiiuSurface STATIC exports.cpp formats.cpp ${CMAKE_SOURCE_DIR}/common/wiiu/surface/layout.cpp texture_cache.cpp ${CMAKE_SOURCE_DIR}/common/wiiu/surface/tiling.cpp
    ${CMAKE_SOURCE_DIR}/runtime/host/dds.cpp ${CMAKE_SOURCE_DIR}/runtime/host/texture_pack.cpp)
target_include_directories(ArkeyanWiiuSurface SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp/thirdparty/xxHash)
target_link_libraries(ArkeyanWiiuSurface PUBLIC ArkeyanWiiuGuest ArkeyanRecompGpu
    PRIVATE ArkeyanHostFiles ArkeyanWiiGlyphs)
arkeyan_quality(ArkeyanWiiuSurface)

# Sizes known from the hardware's rules, tiling there and back, formats, and the cache and the targets on stand-ins for
# the host's GPU and texture packs: ./ArkeyanWiiuSurfaceTest
set(platform posix)
if(WIN32)
    set(platform win32)
endif()
add_executable(ArkeyanWiiuSurfaceTest surface_test.cpp formats.cpp ${CMAKE_SOURCE_DIR}/common/wiiu/surface/layout.cpp texture_cache.cpp ${CMAKE_SOURCE_DIR}/common/wiiu/surface/tiling.cpp
    ${CMAKE_SOURCE_DIR}/consoles/wiiu/gx2/targets.cpp
    ${CMAKE_SOURCE_DIR}/common/host/art/xenos_texture.cpp ${CMAKE_SOURCE_DIR}/common/host/art/etc1.cpp
    ${CMAKE_SOURCE_DIR}/runtime/memory.cpp
    ${CMAKE_SOURCE_DIR}/runtime/platform/platform_${platform}.cpp ${CMAKE_SOURCE_DIR}/runtime/write_watch.cpp)
target_include_directories(ArkeyanWiiuSurfaceTest SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/plume
    ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp/thirdparty/xxHash)
target_link_libraries(ArkeyanWiiuSurfaceTest PRIVATE ArkeyanWiiuGuest SDL3::Headers)
if(WIN32)
    target_compile_definitions(ArkeyanWiiuSurfaceTest PRIVATE _WIN32_WINNT=0x0A00)
    target_link_libraries(ArkeyanWiiuSurfaceTest PRIVATE winmm)
endif()
arkeyan_add_tests(ArkeyanWiiuSurfaceTest)

# The same rules against every texture of a game's own archives: ./ArkeyanWiiuSurfaceCheck <list of .pak files>
add_executable(ArkeyanWiiuSurfaceCheck EXCLUDE_FROM_ALL surface_check.cpp ${CMAKE_SOURCE_DIR}/common/wiiu/surface/layout.cpp ${CMAKE_SOURCE_DIR}/common/wiiu/surface/tiling.cpp)
target_include_directories(ArkeyanWiiuSurfaceCheck PRIVATE ${CMAKE_SOURCE_DIR}/runtime)
target_link_libraries(ArkeyanWiiuSurfaceCheck PRIVATE ArkeyanArtReader)
arkeyan_quality(ArkeyanWiiuSurfaceCheck)
