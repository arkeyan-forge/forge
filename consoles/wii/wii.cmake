# The Wii host's targets, included by runtime/CMakeLists.txt: a name without a folder is the runtime's.
# The Wii host's pieces (docs/runtime/wii/): its address space, the executable's loader, the boot information, the
# guest's messages.
add_library(ArkeyanWii STATIC ${CMAKE_SOURCE_DIR}/consoles/wii/launch.cpp ${CMAKE_SOURCE_DIR}/consoles/wii/audio_out.cpp ${CMAKE_SOURCE_DIR}/consoles/wii/ax.cpp ${CMAKE_SOURCE_DIR}/consoles/wii/ax_mix.cpp ${CMAKE_SOURCE_DIR}/consoles/wii/boot_info.cpp ${CMAKE_SOURCE_DIR}/consoles/wii/executable.cpp
    ${CMAKE_SOURCE_DIR}/consoles/wii/gx_efb.cpp ${CMAKE_SOURCE_DIR}/consoles/wii/gx_fifo.cpp ${CMAKE_SOURCE_DIR}/consoles/wii/gx_thread.cpp ${CMAKE_SOURCE_DIR}/consoles/wii/gx_raster.cpp ${CMAKE_SOURCE_DIR}/consoles/wii/gx_vertex.cpp ${CMAKE_SOURCE_DIR}/consoles/wii/hid.cpp ${CMAKE_SOURCE_DIR}/consoles/wii/ios.cpp ${CMAKE_SOURCE_DIR}/consoles/wii/memory_map.cpp
    ${CMAKE_SOURCE_DIR}/consoles/wii/nand.cpp ${CMAKE_SOURCE_DIR}/consoles/wii/module.cpp host/portal_session.cpp host/portal_copies.cpp ${CMAKE_SOURCE_DIR}/consoles/wii/processor.cpp ${CMAKE_SOURCE_DIR}/consoles/wii/remote.cpp
    ${CMAKE_SOURCE_DIR}/consoles/wii/settings.cpp
    host/portal_emulated.cpp host/portal_identity.cpp host/portal_mixed.cpp host/portal_traffic.cpp)
target_include_directories(ArkeyanWii PUBLIC .)
target_link_libraries(ArkeyanWii PUBLIC ArkeyanWiiGlyphs)
target_include_directories(ArkeyanWii SYSTEM PRIVATE ${ARKEYAN_XENON_UTILS})
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_options(ArkeyanWii PRIVATE "SHELL:-iquote ${ARKEYAN_XENON_UTILS}")
endif()
target_link_libraries(ArkeyanWii PUBLIC ArkeyanHostFiles PRIVATE SDL3::SDL3-static)
add_library(ArkeyanWiiPortalHid STATIC host/portal_hid.cpp host/portal_adpcm.cpp host/portal_async.cpp
    host/portal_speaker.cpp)
target_link_libraries(ArkeyanWiiPortalHid PUBLIC ArkeyanWii PRIVATE SDL3::SDL3-static)
if(APPLE)
    target_link_libraries(ArkeyanWiiPortalHid PRIVATE "-framework IOKit" "-framework CoreFoundation")
elseif(WIN32)
    target_sources(ArkeyanWiiPortalHid PRIVATE host/portal_usb_win.cpp)
    target_compile_definitions(ArkeyanWiiPortalHid PRIVATE _WIN32_WINNT=0x0A00)
    target_link_libraries(ArkeyanWiiPortalHid PRIVATE cfgmgr32 setupapi winusb)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR ANDROID)
    target_sources(ArkeyanWiiPortalHid PRIVATE host/portal_usb.cpp)
endif()
add_executable(ArkeyanWiiLaunchTest ${CMAKE_SOURCE_DIR}/consoles/wii/launch_test.cpp)
target_link_libraries(ArkeyanWiiLaunchTest PRIVATE ArkeyanWii)
arkeyan_add_tests(ArkeyanWiiLaunchTest)
if(ANDROID)
    set_tests_properties(ArkeyanWiiLaunchTest PROPERTIES LABELS android_app) # the test app's (top CMakeLists.txt)
endif()
# Synthetic executables in a mapped address space, the NAND in a scratch folder: ./ArkeyanWiiTest [scratch dir]
add_executable(ArkeyanWiiTest ${CMAKE_SOURCE_DIR}/consoles/wii/wii_test.cpp)
target_link_libraries(ArkeyanWiiTest PRIVATE ArkeyanWii)
add_executable(ArkeyanAxMixTest ${CMAKE_SOURCE_DIR}/consoles/wii/ax_mix_test.cpp)
target_link_libraries(ArkeyanAxMixTest PRIVATE ArkeyanWii)
# The host's sound queue on SDL's dummy driver: ./ArkeyanWiiAudioOutTest
add_executable(ArkeyanWiiAudioOutTest ${CMAKE_SOURCE_DIR}/consoles/wii/audio_out_test.cpp)
target_link_libraries(ArkeyanWiiAudioOutTest PRIVATE ArkeyanWii)
# GX's FIFO: the write-gather pipe's lines, the command processor on hand-made commands: ./ArkeyanGxFifoTest
add_executable(ArkeyanGxFifoTest ${CMAKE_SOURCE_DIR}/consoles/wii/gx_fifo_test.cpp)
target_link_libraries(ArkeyanGxFifoTest PRIVATE ArkeyanWii)
add_executable(ArkeyanGxThreadTest ${CMAKE_SOURCE_DIR}/consoles/wii/gx_thread_test.cpp)
target_link_libraries(ArkeyanGxThreadTest PRIVATE ArkeyanWii)
# GX's vertices decoded and its primitives as triangle lists: ./ArkeyanGxVertexTest
add_executable(ArkeyanGxVertexTest ${CMAKE_SOURCE_DIR}/consoles/wii/gx_vertex_test.cpp)
target_link_libraries(ArkeyanGxVertexTest PRIVATE ArkeyanWii)

# The GX texture formats decoded from pictures the test encodes: ./ArkeyanGxTextureTest
add_executable(ArkeyanGxTextureTest ${CMAKE_SOURCE_DIR}/consoles/wii/gx_texture_test.cpp)
target_link_libraries(ArkeyanGxTextureTest PRIVATE ArkeyanWii)
# Remote 1's samples and the test script's presses: ./ArkeyanWiiRemoteTest
add_executable(ArkeyanWiiRemoteTest ${CMAKE_SOURCE_DIR}/consoles/wii/remote_test.cpp)
target_link_libraries(ArkeyanWiiRemoteTest PRIVATE ArkeyanWii)
add_executable(ArkeyanWiiPortalSessionTest host/portal_session_test.cpp host/local_portal.cpp)
target_compile_definitions(ArkeyanWiiPortalSessionTest PRIVATE ARKEYAN_GAME_ID="test")
target_link_libraries(ArkeyanWiiPortalSessionTest PRIVATE ArkeyanWiiPortalHid SDL3::Headers)
# The Toy Box on the Wii host's event pump, an emulated portal in scratch folders: ./ArkeyanWiiToyboxTest
add_executable(ArkeyanWiiToyboxTest ${CMAKE_SOURCE_DIR}/consoles/wii/toybox_test.cpp host/local_portal.cpp write_watch.cpp)
target_compile_definitions(ArkeyanWiiToyboxTest PRIVATE ARKEYAN_GAME_ID="test")
target_link_libraries(ArkeyanWiiToyboxTest PRIVATE ArkeyanWiiGpu ArkeyanToybox ArkeyanToyboxHost ArkeyanLocalPortal SDL3::Headers)
arkeyan_quality(ArkeyanWiiToyboxTest)
add_executable(ArkeyanWiiHidTest ${CMAKE_SOURCE_DIR}/consoles/wii/hid_test.cpp)
target_link_libraries(ArkeyanWiiHidTest PRIVATE ArkeyanWii)
target_include_directories(ArkeyanWiiHidTest SYSTEM PRIVATE ${ARKEYAN_XENON_UTILS})
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_options(ArkeyanWiiHidTest PRIVATE "SHELL:-iquote ${ARKEYAN_XENON_UTILS}")
endif()
# The EFB's copy to the external frame buffer (YUYV) and back: ./ArkeyanGxEfbTest
add_executable(ArkeyanGxEfbTest ${CMAKE_SOURCE_DIR}/consoles/wii/gx_efb_test.cpp)
target_link_libraries(ArkeyanGxEfbTest PRIVATE ArkeyanWii)
# GX's software rasteriser on synthetic vertices and FIFO state: ./ArkeyanGxRasterTest
add_executable(ArkeyanGxRasterTest ${CMAKE_SOURCE_DIR}/consoles/wii/gx_raster_test.cpp)
target_link_libraries(ArkeyanGxRasterTest PRIVATE ArkeyanWii)

add_library(ArkeyanWiiGpu STATIC ${CMAKE_SOURCE_DIR}/consoles/wii/gx_gpu.cpp ${CMAKE_SOURCE_DIR}/consoles/wii/video.cpp)
target_include_directories(ArkeyanWiiGpu PUBLIC .)
target_include_directories(ArkeyanWiiGpu SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp/thirdparty/xxHash)
target_link_libraries(ArkeyanWiiGpu PUBLIC ArkeyanWii ArkeyanRecompGpu ArkeyanToybox)
arkeyan_quality(ArkeyanWiiGpu)
set(GX_TEST_PLATFORM platform/platform_posix.cpp)
if(WIN32)
    set(GX_TEST_PLATFORM platform/platform_win32.cpp)
endif()
add_executable(ArkeyanGxGpuTest ${CMAKE_SOURCE_DIR}/consoles/wii/gx_gpu_test.cpp ${CMAKE_SOURCE_DIR}/common/host/collection/datadir.cpp write_watch.cpp ${GX_TEST_PLATFORM})
if(WIN32)
    target_link_libraries(ArkeyanGxGpuTest PRIVATE winmm)
endif()
target_link_libraries(ArkeyanGxGpuTest PRIVATE ArkeyanWiiGpu)
arkeyan_add_tests(ArkeyanGxGpuTest)
set_tests_properties(ArkeyanGxGpuTest PROPERTIES SKIP_RETURN_CODE 77)

