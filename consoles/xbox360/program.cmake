# The Xbox 360's program, included by runtime/CMakeLists.txt: a name without a folder is the runtime's.
set(ARKEYAN_RUNTIME_SOURCES
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/apu/xma_context.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/bink_display.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/capture.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/command_buffers.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/device.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/place_swap.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/render.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/resolve_writeback.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/resource_lock.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/ring.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/ultrawide.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/upscale.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/shaders.cpp
    d3d/xenos.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/null_gpu.cpp
    game.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/main.cpp
    memory.cpp
    write_watch.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/loader.cpp
    platform/jmpbuf.cpp
    platform/timebase.cpp
    host/pause.cpp
    ${ARKEYAN_PLATFORM_SOURCES}
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/thread.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/indirect_call_guard.cpp
    vfs.cpp
    disc/layer.cpp
    ${CMAKE_SOURCE_DIR}/common/disc/rvz.cpp
    ${CMAKE_SOURCE_DIR}/common/disc/sha1.cpp
    ${CMAKE_SOURCE_DIR}/common/disc/wii_disc.cpp
    disc/wiiu_title.cpp
    disc/wua.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/audio.cpp
    host/audio.cpp
    host/display.cpp
    host/shader_wait.cpp
    host/dds.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/glyphs.cpp
    host/glyph_models.cpp
    host/glyph_assets.cpp
    host/texture_pack.cpp
    host/game_options.cpp
    ${ARKEYAN_COLLECTION_SOURCES}
    ${ARKEYAN_ART_SOURCES}
    host/input.cpp
    host/player_devices.cpp
    host/active_device.cpp
    host/mouse_input.cpp
    host/sdl_hints.cpp
    host/launcher.cpp
    host/launcher_config.cpp
    host/launcher_games.cpp
    host/portable.cpp
    host/xex_title.cpp
    ${CMAKE_SOURCE_DIR}/common/host/collection/achievements.cpp
    host/log.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/gamemenu.cpp
    host/gamemenu_debug.cpp
    host/machine_state.cpp
    host/perf_log.cpp
    host/report.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/portal.cpp
    host/portal_probe_main.cpp
    host/shared_collection.cpp
    host/portal_adpcm.cpp
    host/portal_async.cpp
    host/portal_emulated.cpp
    host/portal_identity.cpp
    host/portal_mixed.cpp
    host/portal_copies.cpp
    host/portal_online_toys.cpp
    host/portal_toys.cpp
    host/portal_toys_main.cpp
    host/portal_speaker.cpp
    host/portal_traffic.cpp
    host/portal_hid.cpp
    host/portal_usb.cpp
    host/windows_devices.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/toybox_host_xbox.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/files.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/imports_giants.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/imports_swapforce.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/imports_trapteam.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/input.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/memory.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/module.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/net.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/objects.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/overlapped.cpp
    kernel/guest_format.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/printf.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/portal.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/rtl_time.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/strings.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/stubs.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/sync.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/system.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/threads.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/video.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/xam.cpp
    host/recomp_achievements.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/xam_achievements.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/xam_content.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/xam_notify.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/xam_user.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/xconfig.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/xma.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/xmp.cpp)
# Android: SDL's activity loads the runtime as libmain.so and calls its SDL_main (consoles/xbox360/main.cpp).
if(ANDROID)
    add_library(ArkeyanRuntime SHARED ${ARKEYAN_RUNTIME_SOURCES})
else()
    add_executable(ArkeyanRuntime ${ARKEYAN_RUNTIME_SOURCES})
endif()
if(ANDROID)
    set_target_properties(ArkeyanRuntime PROPERTIES OUTPUT_NAME main)
else()
    set_target_properties(ArkeyanRuntime PROPERTIES OUTPUT_NAME "${ARKEYAN_RUNTIME_NAME}")
endif()
if(NOT ARKEYAN_KIT_BUILD)
    if(WIN32)
        string(REPLACE "." "," ARKEYAN_GAME_VERSION_PARTS "${ARKEYAN_GAME_VERSION}.0")
        set(ARKEYAN_ICON_RESOURCE "")
        if(EXISTS "${ARKEYAN_GAME_ICON_DIR}/game_icon.ico")
            set(ARKEYAN_ICON_RESOURCE "1 ICON \"${ARKEYAN_GAME_ICON_DIR}/game_icon.ico\"")
        endif()
        configure_file(${CMAKE_SOURCE_DIR}/tools/arkeyan-builder/game.rc.in game.rc @ONLY)
        target_sources(ArkeyanRuntime PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/game.rc)
    endif()
    if(EXISTS "${ARKEYAN_GAME_ICON_DIR}/game_icon.png")
        if(APPLE)
            target_sources(ArkeyanRuntime PRIVATE "${ARKEYAN_GAME_ICON_DIR}/game_icon.png")
            set_source_files_properties("${ARKEYAN_GAME_ICON_DIR}/game_icon.png" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
        else()
            add_custom_command(TARGET ArkeyanRuntime POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ARKEYAN_GAME_ICON_DIR}/game_icon.png" "$<TARGET_FILE_DIR:ArkeyanRuntime>/game_icon.png"
                VERBATIM)
        endif()
    else()
        message(STATUS "No local disc icon family: generate it with Arkeyan-Builder --icon-only; platform defaults apply")
    endif()
endif()
target_compile_definitions(ArkeyanRuntime PRIVATE ARKEYAN_VERSION="${PROJECT_VERSION}")
include(${CMAKE_SOURCE_DIR}/cmake/build_id.cmake)
arkeyan_build_id(host/log.cpp)

target_sources(ArkeyanRuntime PRIVATE ${CMAKE_SOURCE_DIR}/consoles/xbox360/inflate.cpp)
target_link_libraries(ArkeyanRuntime PRIVATE ArkeyanMiniz)

# XMA audio (Wwise music and sound effects) is decoded with FFmpeg's libavcodec: the minimal static LGPL build of
# tools/ffmpeg/build.sh (built into the build tree by default, or ARKEYAN_FFMPEG_ROOT), else a system one through
# pkg-config. GPL/non-free FFmpeg builds are rejected at configure time.
include(${CMAKE_SOURCE_DIR}/cmake/ffmpeg.cmake)
arkeyan_setup_ffmpeg(ArkeyanRuntime)

# The engine's hooks (engines/<engine>/) and the game's adapter (games/*/<id>/) are compiled into the runtime: the hooks
# override the game's translated functions, the adapter answers game.h.
file(GLOB ARKEYAN_ENGINE_SOURCES CONFIGURE_DEPENDS ${ARKEYAN_ENGINE_DIR}/*.cpp)
file(GLOB ARKEYAN_GAME_SOURCES CONFIGURE_DEPENDS ${ARKEYAN_GAME_DIR}/*.cpp)
list(FILTER ARKEYAN_GAME_SOURCES EXCLUDE REGEX "_test\\.cpp$")
target_sources(ArkeyanRuntime PRIVATE ${ARKEYAN_ENGINE_SOURCES} ${ARKEYAN_GAME_SOURCES})
# A disc edition of other code (docs/tools/edition_finder.md): its own addresses.h, made from its edition report by
# tools/editions/from_report.py, found before the game's.
set(ARKEYAN_EDITION "" CACHE STRING "Media ID of a disc edition whose games/*/<id>/editions/<ID>/addresses.h to build with")
set(ARKEYAN_ADDRESSES ${ARKEYAN_GAME_DIR}/addresses.h)
if(ARKEYAN_EDITION)
    set(ARKEYAN_ADDRESSES ${ARKEYAN_GAME_DIR}/editions/${ARKEYAN_EDITION}/addresses.h)
    if(NOT EXISTS ${ARKEYAN_ADDRESSES})
        message(FATAL_ERROR "no ${ARKEYAN_ADDRESSES}")
    endif()
endif()
# The other runtime files reach the game through game_hooks.h only: its addresses.h is forwarded from a folder of the
# build tree, so that their compile commands are the same for every game, and tools/make_kit.sh, which builds the
# games one after the other in one tree, compiles them once.
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/game/addresses.h CONTENT "#include \"${ARKEYAN_ADDRESSES}\"\n")
target_include_directories(ArkeyanRuntime PRIVATE . ${CMAKE_CURRENT_BINARY_DIR}/game
    ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp/thirdparty/xxHash ${CMAKE_SOURCE_DIR}/thirdparty/stb)
set(ARKEYAN_GAME_INCLUDES ${ARKEYAN_GAME_DIR} ${ARKEYAN_ENGINE_DIR})
if(ARKEYAN_EDITION)
    list(PREPEND ARKEYAN_GAME_INCLUDES ${ARKEYAN_GAME_DIR}/editions/${ARKEYAN_EDITION})
endif()
set_property(SOURCE ${ARKEYAN_ENGINE_SOURCES} ${ARKEYAN_GAME_SOURCES} APPEND PROPERTY INCLUDE_DIRECTORIES ${ARKEYAN_GAME_INCLUDES})
# Button glyphs are drawn with the embedded Bungee and stb_truetype (ArkeyanGlyphDraw, below).
target_include_directories(ArkeyanRuntime SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/stb) # stb's warnings are not ours
if(ARKEYAN_UWP)
    # Xbox present test (tools/xbox/presenttest): a small separate package, built on request.
    add_executable(ArkeyanPresentTest WIN32 EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tools/xbox/presenttest/main.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/uwp/uwp_compat.cpp)
    target_include_directories(ArkeyanPresentTest PRIVATE ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/uwp)
    target_link_libraries(ArkeyanPresentTest PRIVATE plume)
    target_link_options(ArkeyanPresentTest PRIVATE -municode)
endif()
# The Toy Box's libraries first, so that each library is named once on the link line (macOS's linker warns).
target_link_libraries(ArkeyanRuntime PRIVATE ArkeyanToybox ArkeyanGlyphDraw ArkeyanRecompLib ArkeyanRecompGpu ArkeyanXenonUtils fmt::fmt SDL3::SDL3-static libzstd_static)
# ppc_context.h and ppc_config.h are XenonRecomp's output: system headers here, so their warnings stay out of ours. System
# directories come after every -I one, so XenonUtils (which has its own ppc_context.h) is one too, after the game's.
target_include_directories(ArkeyanRuntime SYSTEM PRIVATE ${ARKEYAN_PPC_DIR} ${ARKEYAN_XENON_UTILS})
# The checks (ARKEYAN_TESTS_ONLY, no game data): the runtime and the tests that use the guest's context are not built, but
# clang-tidy parses their sources from the compile database; consoles/xbox360/tidy/ppc_config.h stands in for the generated one.
function(arkeyan_tidy_standin target)
    if(ARKEYAN_TESTS_ONLY AND NOT EXISTS ${ARKEYAN_PPC_DIR}/ppc_config.h)
        target_include_directories(${target} SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/consoles/xbox360/tidy)
    endif()
endfunction()
arkeyan_tidy_standin(ArkeyanRuntime)
# ARKEYAN_LAYOUT_RECORD: consoles/xbox360/layout/ppc_config.h, before ppc/, gives runtime sources the four bounds from the active layout;
# consoles/xbox360/guest_layout_record.cpp builds the record from the generated constants.
function(arkeyan_layout_record target)
    if(ARKEYAN_LAYOUT_RECORD)
        target_sources(${target} PRIVATE ${CMAKE_SOURCE_DIR}/consoles/xbox360/guest_layout.cpp
            ${CMAKE_SOURCE_DIR}/consoles/xbox360/guest_layout_record.cpp)
        target_compile_definitions(${target} PRIVATE ARKEYAN_LAYOUT_RECORD)
        target_include_directories(${target} SYSTEM BEFORE PRIVATE ${CMAKE_SOURCE_DIR}/consoles/xbox360/layout)
    endif()
endfunction()
arkeyan_layout_record(ArkeyanRuntime)
# Linux's C library has its own byteswap.h, found before a SYSTEM directory (Android's too).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR ANDROID)
    target_compile_options(ArkeyanRuntime PRIVATE "SHELL:-iquote ${ARKEYAN_XENON_UTILS}")
endif()
arkeyan_crash_names(ArkeyanRuntime)

# On Windows/packaged builds, copy third-party notices into the output directory.
if(WIN32)
    target_sources(ArkeyanRuntime PRIVATE platform/win32/SSARecomp.rc)
    target_compile_definitions(ArkeyanRuntime PRIVATE _WIN32_WINNT=0x0A00) # Windows 10
    if(NOT ARKEYAN_UWP)
        target_link_libraries(ArkeyanRuntime PRIVATE winmm)
    endif()
    target_link_libraries(ArkeyanRuntime PRIVATE ws2_32) # the Toy Box link (${CMAKE_SOURCE_DIR}/common/host/toybox_socket.cpp)
    if(NOT ARKEYAN_UWP)
        target_link_libraries(ArkeyanRuntime PRIVATE cfgmgr32) # each portal's driver, read only (host/portal_usb.cpp)
        # The Xbox portals: WinUSB devices, and the Xbox One portal through Windows' Xbox driver
        target_sources(ArkeyanRuntime PRIVATE host/portal_usb_win.cpp host/portal_gip_win.cpp)
        target_link_libraries(ArkeyanRuntime PRIVATE winusb runtimeobject ole32)
    endif()
    add_custom_command(TARGET ArkeyanRuntime POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.md
            $<TARGET_FILE_DIR:ArkeyanRuntime>/THIRD_PARTY_NOTICES.md
        VERBATIM)
endif()

if(ARKEYAN_UWP)
    # Xbox Dev Mode (UWP app, packaged by tools/xbox/package.sh): host/uwp replaces consoles/xbox360/main.cpp and the SDL host
    # (window and events, audio, launcher, real portals).
    get_target_property(ARKEYAN_SOURCES ArkeyanRuntime SOURCES)
    list(REMOVE_ITEM ARKEYAN_SOURCES ${CMAKE_SOURCE_DIR}/consoles/xbox360/main.cpp host/sdl_hints.cpp host/mouse_input.cpp host/audio.cpp host/launcher.cpp host/launcher_config.cpp host/portable.cpp host/xex_title.cpp host/log.cpp host/portal_hid.cpp
        host/portal_usb.cpp host/windows_devices.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/gamemenu.cpp host/perf_log.cpp host/report.cpp)
    set_property(TARGET ArkeyanRuntime PROPERTY SOURCES ${ARKEYAN_SOURCES} host/audio_xaudio2.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/uwp/main.cpp
        ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/uwp/portal_backends.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/uwp/settings_uwp.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/uwp/settings_file.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/uwp/uwp_compat.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/uwp/cpu_check.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/uwp/gamemenu_uwp.cpp)
    # The CPU check runs before any other code, so it stays on the baseline whatever ARKEYAN_UWP_MARCH (toolchain file).
    set_source_files_properties(${CMAKE_SOURCE_DIR}/consoles/xbox360/host/uwp/cpu_check.cpp PROPERTIES COMPILE_OPTIONS "-march=btver2")
    if(NOT ARKEYAN_UWP_MARCH STREQUAL "btver2")
        target_compile_definitions(ArkeyanRuntime PRIVATE ARKEYAN_REQUIRE_X86_64_V3)
    endif()
    set_target_properties(ArkeyanRuntime PROPERTIES WIN32_EXECUTABLE ON)
    target_link_options(ArkeyanRuntime PRIVATE -municode)
    # Shared files that include SDL's headers (see ARKEYAN_UWP_DESKTOP_FAMILY in the root CMakeLists.txt).
    set_source_files_properties(host/display.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/portal.cpp host/portal_emulated.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/xam_content.cpp
        host/recomp_achievements.cpp host/settings.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/uwp/settings_uwp.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/uwp/settings_file.cpp host/game_options.cpp host/gamemenu_debug.cpp host/toybox.cpp host/toybox/draw.cpp host/touch.cpp host/toybox/menu.cpp host/toybox/model.cpp host/toybox/trap_villain.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/uwp/gamemenu_uwp.cpp
        ${CMAKE_SOURCE_DIR}/common/host/art/game_art.cpp ${CMAKE_SOURCE_DIR}/common/host/art/game_text.cpp
        ${CMAKE_SOURCE_DIR}/common/host/collection/catalogue.cpp ${CMAKE_SOURCE_DIR}/common/host/collection/collection.cpp ${CMAKE_SOURCE_DIR}/common/host/collection/icons.cpp
        PROPERTIES COMPILE_OPTIONS "${ARKEYAN_UWP_DESKTOP_FAMILY}")
    set_source_files_properties(gpu/gpu.cpp DIRECTORY gpu PROPERTIES COMPILE_OPTIONS "${ARKEYAN_UWP_DESKTOP_FAMILY}")
endif()

# The game's version in its window title (games/*/<id>/game.txt, read by the top CMakeLists.txt): consoles/xbox360/main.cpp only, so a new
# version leaves the other files' compile commands (and the kit's compile.args) unchanged.
set_source_files_properties(${CMAKE_SOURCE_DIR}/consoles/xbox360/main.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/uwp/main.cpp PROPERTIES COMPILE_DEFINITIONS ARKEYAN_GAME_VERSION="${ARKEYAN_GAME_VERSION}")
arkeyan_build_id(${CMAKE_SOURCE_DIR}/consoles/xbox360/host/uwp/main.cpp)
# The game's id, for the same reason: only the files that read it differ between games.
set_property(SOURCE ${CMAKE_SOURCE_DIR}/consoles/xbox360/main.cpp host/log.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/portal.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/gamemenu.cpp host/gamemenu_debug.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/toybox_host_xbox.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/files.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/xam_achievements.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/xam_achievements_test.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/xam_content.cpp APPEND PROPERTY COMPILE_DEFINITIONS
    ARKEYAN_GAME_ID="${ARKEYAN_GAME}")
target_link_libraries(ArkeyanRuntime PRIVATE ArkeyanNetplayTransport)
