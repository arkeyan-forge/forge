# XenosRecomp's compiler on Android (tools/android/build.sh shaders): the library built from source, in place of
# dxc-bin's prebuilt ones, which have no Android build. Read by XenosRecomp's project through CMAKE_PROJECT_INCLUDE.
if(NOT TARGET Microsoft::DirectXShaderCompiler)
    add_library(Microsoft::DirectXShaderCompiler SHARED IMPORTED)
    set_target_properties(Microsoft::DirectXShaderCompiler PROPERTIES
        IMPORTED_LOCATION "${ARKEYAN_DXC_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_LIST_DIR}/../../thirdparty/XenosRecomp/thirdparty/dxc-bin/inc")
endif()
