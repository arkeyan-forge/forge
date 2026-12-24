# The Wii U host (docs/runtime/wiiu/): one library a folder, each with its own list of sources and tests.
set(ARKEYAN_WIIU_PPC_DIR "" CACHE PATH "XenonRecomp output of a Wii U game (private/superchargers_wiiu/ppc): builds ArkeyanWiiuRuntime")

add_library(ArkeyanWiiuGuest INTERFACE)
target_include_directories(ArkeyanWiiuGuest INTERFACE ${CMAKE_SOURCE_DIR}/runtime)
if(ARKEYAN_WIIU_PPC_DIR)
    target_include_directories(ArkeyanWiiuGuest SYSTEM BEFORE INTERFACE ${ARKEYAN_WIIU_PPC_DIR})
else()
    target_include_directories(ArkeyanWiiuGuest SYSTEM BEFORE INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/stub)
endif()
target_include_directories(ArkeyanWiiuGuest SYSTEM INTERFACE ${CMAKE_SOURCE_DIR}/thirdparty/XenonRecomp/thirdparty/simde
    ${CMAKE_SOURCE_DIR}/thirdparty/XenonRecomp/XenonUtils)

foreach(area loader coreinit system surface latte gx2 snd input)
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/${area}/CMakeLists.txt)
        add_subdirectory(${area})
    endif()
endforeach()
