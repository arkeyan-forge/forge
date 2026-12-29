# ArkeyanLatteRecomp, a Wii U game's shader translator (docs/runtime/wiiu/): runtime/wiiu/latte writes the HLSL,
# XenosRecomp's own compiler driver makes the DXIL, SPIR-V and AIR of it. Built on demand: only the kits and a developer
# need it, and DXC comes for the usual build machines only.
if(ANDROID)
    return()
endif()
set(XENOS_ROOT ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp)
if(NOT TARGET Microsoft::DirectXShaderCompiler)
    add_subdirectory(${XENOS_ROOT}/thirdparty/dxc-bin ${CMAKE_CURRENT_BINARY_DIR}/dxc-bin)
endif()

# XenosRecomp's sources, without our warnings.
add_library(ArkeyanShaderCompilers STATIC EXCLUDE_FROM_ALL ${XENOS_ROOT}/XenosRecomp/dxc_compiler.cpp
    ${XENOS_ROOT}/thirdparty/smol-v/source/smolv.cpp)
if(APPLE)
    target_sources(ArkeyanShaderCompilers PRIVATE ${XENOS_ROOT}/XenosRecomp/air_compiler.cpp)
endif()
if(MINGW) # before pch.h, as tools/make_kit.sh does for XenosRecomp
    target_precompile_headers(ArkeyanShaderCompilers PRIVATE ${CMAKE_SOURCE_DIR}/tools/arkeyan-builder/xenos_mingw.h)
endif()
target_precompile_headers(ArkeyanShaderCompilers PRIVATE ${XENOS_ROOT}/XenosRecomp/pch.h)
target_include_directories(ArkeyanShaderCompilers SYSTEM PUBLIC ${XENOS_ROOT}/XenosRecomp
    ${XENOS_ROOT}/thirdparty/smol-v/source ${XENOS_ROOT}/thirdparty/xxHash)
target_compile_definitions(ArkeyanShaderCompilers PUBLIC XXH_INLINE_ALL)
target_link_libraries(ArkeyanShaderCompilers PUBLIC Microsoft::DirectXShaderCompiler fmt::fmt libzstd_static)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(ArkeyanShaderCompilers PUBLIC -fms-extensions PRIVATE -w)
endif()

add_executable(ArkeyanLatteRecomp EXCLUDE_FROM_ALL latte_main.cpp latte_shaders.cpp
    ${CMAKE_SOURCE_DIR}/runtime/wiiu/latte/program.cpp ${CMAKE_SOURCE_DIR}/runtime/wiiu/latte/translate.cpp
    ${CMAKE_SOURCE_DIR}/runtime/wiiu/loader/rpx.cpp)
target_include_directories(ArkeyanLatteRecomp PRIVATE ${CMAKE_SOURCE_DIR}/runtime)
target_link_libraries(ArkeyanLatteRecomp PRIVATE ArkeyanShaderCompilers ArkeyanArtReader ArkeyanBuilderMiniz)
if(WIN32)
    configure_file(latte_recomp.rc.in latte_recomp.rc @ONLY) # UTF-8 paths, the kit's version
    target_sources(ArkeyanLatteRecomp PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/latte_recomp.rc)
    target_include_directories(ArkeyanLatteRecomp PRIVATE ${CMAKE_SOURCE_DIR}/runtime/platform/win32)
    target_link_libraries(ArkeyanLatteRecomp PRIVATE Microsoft::DXIL)
else()
    # DXC is found beside the program, in the kit as in the build folder; no path of the build machine stays in it.
    set_target_properties(ArkeyanLatteRecomp PROPERTIES SKIP_BUILD_RPATH ON)
    target_link_options(ArkeyanLatteRecomp PRIVATE "-Wl,-rpath,$<IF:$<PLATFORM_ID:Darwin>,@executable_path,$ORIGIN>")
endif()
add_custom_command(TARGET ArkeyanLatteRecomp POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different
    $<TARGET_FILE:Microsoft::DirectXShaderCompiler> $<$<PLATFORM_ID:Windows>:$<TARGET_FILE:Microsoft::DXIL>>
    $<TARGET_FILE_DIR:ArkeyanLatteRecomp> COMMAND_EXPAND_LISTS)
arkeyan_quality(ArkeyanLatteRecomp)

add_executable(ArkeyanLatteShadersTest latte_shaders_test.cpp latte_shaders.cpp
    ${CMAKE_SOURCE_DIR}/runtime/wiiu/latte/program.cpp ${CMAKE_SOURCE_DIR}/runtime/wiiu/latte/translate.cpp
    ${CMAKE_SOURCE_DIR}/runtime/wiiu/loader/rpx.cpp)
target_include_directories(ArkeyanLatteShadersTest PRIVATE ${CMAKE_SOURCE_DIR}/runtime)
target_include_directories(ArkeyanLatteShadersTest SYSTEM PRIVATE ${XENOS_ROOT}/thirdparty/xxHash)
target_link_libraries(ArkeyanLatteShadersTest PRIVATE ArkeyanArtReader ArkeyanBuilderMiniz)
arkeyan_add_tests(ArkeyanLatteShadersTest)
