cmake_minimum_required(VERSION 3.20)
project(ArkeyanRuntime VERSION 0.1.0 LANGUAGES CXX C)
set(ARKEYAN_KIT_VERSION "0.0.0" CACHE STRING "The kit's version (tools/make_kit.sh): Windows exe details, Arkeyan-Builder --capabilities")
if(WIN32)
    enable_language(RC)
    # A Windows version resource takes four numbers: a beta or a test kit (0.9.9b3-4-gabc1234) keeps its first three.
    string(REGEX MATCH "^[0-9]+\\.[0-9]+\\.[0-9]+" kit_version_numbers "${ARKEYAN_KIT_VERSION}")
    if(NOT kit_version_numbers)
        set(kit_version_numbers 0.0.0)
    endif()
    string(REPLACE "." "," ARKEYAN_KIT_VERSION_PARTS "${kit_version_numbers}.0")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(cmake/OlderNames.cmake)

# No fused multiply-add the code does not ask for, in every target: arm64 compilers fuse a*b+c by default and x86-64
# ones without FMA (the Windows baseline) cannot, so the same game code rounded differently on a Mac and a Windows PC
# and an online session between them went out of sync (docs/runtime/host/netplay.md, "A Mac and a Windows PC").
if(NOT MSVC)
    add_compile_options(-ffp-contract=off)
endif()

# Android: a test program also runs inside the test app (tools/android/runtime_test.sh), which loads it as a library
# and calls its main; SDL's JNI_OnLoad, linked in, registers SDL's Java side with it.
if(ANDROID)
    add_link_options("LINKER:--export-dynamic-symbol=main" "LINKER:--export-dynamic-symbol=JNI_OnLoad")
endif()

# Warnings, sanitizers and ctest registration for our own targets (never ArkeyanRecompLib or thirdparty/).
include(cmake/Quality.cmake)
# The checks (tools/ci/run.sh): only the host libraries and unit tests, without private/<game>/ppc (no game data).
option(ARKEYAN_TESTS_ONLY "Skip the translated game code: only the host unit tests and tools (tools/ci/run.sh)" OFF)
if(ARKEYAN_TESTS_ONLY)
    set(ARKEYAN_FFMPEG OFF CACHE BOOL "" FORCE) # the unit tests decode no audio
endif()

# The game this build recompiles (docs/architecture/layout.md): ssa (Spyro's Adventure, the default), giants, swapforce,
# trapteam, superchargers or imaginators.
# It selects games/*/<game>/ (addresses.h: the guest addresses the hooks use; adapter.cpp: runtime/game.h) and the
# engine's hooks, games/spyros-adventure/lux/ or engines/alchemy/ (docs/architecture/layout.md).
set(ARKEYAN_GAME ssa CACHE STRING "Game to build: ssa, giants, swapforce, trapteam, superchargers or imaginators")
set_property(CACHE ARKEYAN_GAME PROPERTY STRINGS ssa giants swapforce trapteam superchargers imaginators)
if(NOT ARKEYAN_GAME MATCHES "^(ssa|giants|swapforce|trapteam|superchargers|imaginators)$")
    message(FATAL_ERROR "ARKEYAN_GAME=${ARKEYAN_GAME}: use ssa, giants, swapforce, trapteam, superchargers or imaginators")
endif()
# The folder of a game id: games/<repository>/<id>, one repository for a game's editions.
function(arkeyan_game_dir out id)
    file(GLOB found ${CMAKE_SOURCE_DIR}/games/*/${id}/game.txt)
    if(NOT found)
        message(FATAL_ERROR "No games/*/${id}/: run git submodule update --init")
    endif()
    get_filename_component(found ${found} DIRECTORY)
    set(${out} ${found} PARENT_SCOPE)
endfunction()
arkeyan_game_dir(ARKEYAN_GAME_DIR ${ARKEYAN_GAME})
# The engine the game runs on: its hooks are compiled in with the runtime.
if(ARKEYAN_GAME MATCHES "^(giants|swapforce|trapteam|superchargers|imaginators)$")
    set(ARKEYAN_ENGINE alchemy)
else()
    set(ARKEYAN_ENGINE lux)
endif()
set(ARKEYAN_ENGINE_DIR ${CMAKE_SOURCE_DIR}/engines/alchemy)
if(ARKEYAN_ENGINE STREQUAL lux)
    set(ARKEYAN_ENGINE_DIR ${CMAKE_SOURCE_DIR}/games/spyros-adventure/lux)
endif()
# The catalogue id of the game this tree builds (its data folder, saves, launcher row), ARKEYAN_GAME_ID, is defined for
# the files that read it only (runtime/CMakeLists.txt).
# The game's own version (games/*/<id>/game.txt, raised with each fix), shown in its window title: defined for
# consoles/xbox360/main.cpp only (runtime/CMakeLists.txt), so a new version does not change the game code's compile command.
file(STRINGS ${ARKEYAN_GAME_DIR}/game.txt ARKEYAN_GAME_VERSION REGEX "^version=")
string(REPLACE "version=" "" ARKEYAN_GAME_VERSION "${ARKEYAN_GAME_VERSION}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${ARKEYAN_GAME_DIR}/game.txt)

# Our changes to submodules (patches/), applied to a fresh checkout.
include(cmake/patches.cmake)

# XenonRecomp decodes with our own PowerPC decoder (tools/recompilers/xenonrecomp/ppc_decoder.cpp); binutils' is not built.
set(ARKEYAN_PPC_DECODER_DIR ${CMAKE_SOURCE_DIR}/tools/recompilers/xenonrecomp)
add_subdirectory(thirdparty/XenonRecomp)
if(WIN32 AND NOT ARKEYAN_UWP)
    # Our kit build of the upstream translator: keep its attribution and identify the kit version.
    configure_file(tools/arkeyan-builder/xenonrecomp.rc.in xenonrecomp.rc @ONLY)
    target_sources(XenonRecomp PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/xenonrecomp.rc)
    target_include_directories(XenonRecomp PRIVATE ${CMAKE_SOURCE_DIR}/runtime/platform/win32)
endif()
# XenonUtils for the runtime: the same sources without disasm.cpp and the decoder, which only the translator needs.
set(ARKEYAN_XENON_UTILS ${CMAKE_SOURCE_DIR}/thirdparty/XenonRecomp/XenonUtils)
set(ARKEYAN_XENON_THIRDPARTY ${CMAKE_SOURCE_DIR}/thirdparty/XenonRecomp/thirdparty)
add_library(ArkeyanXenonUtils STATIC
    ${ARKEYAN_XENON_UTILS}/xex.cpp
    ${ARKEYAN_XENON_UTILS}/image.cpp
    ${ARKEYAN_XENON_UTILS}/xdbf_wrapper.cpp
    ${ARKEYAN_XENON_UTILS}/xex_patcher.cpp
    ${ARKEYAN_XENON_UTILS}/memory_mapped_file.cpp
    ${ARKEYAN_XENON_THIRDPARTY}/libmspack/libmspack/mspack/lzxd.c
    ${ARKEYAN_XENON_THIRDPARTY}/tiny-AES-c/aes.c)
target_compile_definitions(ArkeyanXenonUtils PRIVATE NOMINMAX)
# SYSTEM: XenonUtils' own warnings (xbox.h) stay out of the targets that include it.
target_include_directories(ArkeyanXenonUtils SYSTEM
    PUBLIC ${ARKEYAN_XENON_UTILS} ${ARKEYAN_XENON_THIRDPARTY}/simde
    PRIVATE ${ARKEYAN_XENON_THIRDPARTY}/libmspack/libmspack/mspack ${ARKEYAN_XENON_THIRDPARTY}/tiny-AES-c
        ${ARKEYAN_XENON_THIRDPARTY}/TinySHA1)
if(MINGW OR ANDROID OR CMAKE_CXX_COMPILER MATCHES "/zig$")
    # fmt's format.h calls malloc/free without including <cstdlib>, which libc++ does not pull in on mingw (nor
    # zig's, the Linux kit's, nor the Android NDK's).
    target_compile_options(fmt PUBLIC "$<$<COMPILE_LANGUAGE:CXX>:SHELL:-include cstdlib>")
endif()

if(ARKEYAN_UWP)
    # Code that only builds against the desktop API family of the Windows headers: SDL's headers refuse
    # WINAPI_FAMILY_APP, and XenonUtils has desktop-only code the runtime never calls. Imports still come from the UWP
    # umbrella library only (tools/xbox/check_uwp_imports.sh checks the executable).
    set(ARKEYAN_UWP_DESKTOP_FAMILY -UWINAPI_FAMILY -DWINAPI_FAMILY=WINAPI_FAMILY_DESKTOP_APP)
    target_compile_options(XenonUtils PRIVATE ${ARKEYAN_UWP_DESKTOP_FAMILY})
    target_compile_options(ArkeyanXenonUtils PRIVATE ${ARKEYAN_UWP_DESKTOP_FAMILY})
    # SDL 3 does not support UWP. The UWP host implements the few SDL calls the shared runtime code makes, against
    # SDL's headers, and stands in for SDL3::SDL3-static.
    add_library(SDL3-static STATIC consoles/xbox360/host/uwp/sdl_subset.cpp)
    target_include_directories(SDL3-static PUBLIC thirdparty/SDL/include PRIVATE runtime thirdparty/stb)
    target_compile_options(SDL3-static PRIVATE ${ARKEYAN_UWP_DESKTOP_FAMILY})
    add_library(SDL3::SDL3-static ALIAS SDL3-static)
else()
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    if(ARKEYAN_TESTS_ONLY)
        # The unit tests open no window: SDL without X11 or Wayland, so the checks need none of their packages.
        set(SDL_UNIX_CONSOLE_BUILD ON CACHE BOOL "" FORCE)
        set(SDL_X11 OFF CACHE BOOL "" FORCE)
        set(SDL_WAYLAND OFF CACHE BOOL "" FORCE)
    endif()
    add_subdirectory(thirdparty/SDL EXCLUDE_FROM_ALL)
    # ccache cannot cache a compile that reads a precompiled header (the kits' KIT_CCACHE=1); the library is
    # byte-identical without it.
    set_target_properties(SDL3-static PROPERTIES DISABLE_PRECOMPILE_HEADERS ON)
endif()
# #72 step 2: the runtime reads the code layout from a record LoadXex checks (consoles/xbox360/guest_layout.h), not from ppc/'s
# constants. Translated code is unchanged. OFF builds the runtime exactly as before.
option(ARKEYAN_LAYOUT_RECORD "Runtime: the code layout from a checked record instead of compiled-in bounds" OFF)
# macOS test configuration: the Vulkan backend over MoltenVK instead of Metal, to run the Khronos validation layer
# (docs/runtime/gpu/plume_backends.md). Not for players.
option(ARKEYAN_MACOS_VULKAN "macOS: Vulkan (MoltenVK) instead of Metal, for the validation layers" OFF)
option(ARKEYAN_VULKAN_VALIDATION "Enable the Vulkan validation layer in plume even in a Release build" OFF)
include(thirdparty/plume.cmake)

# zstd unpacks the translated shader cache (it comes with XenosRecomp).
set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(thirdparty/XenosRecomp/thirdparty/zstd/build/cmake EXCLUDE_FROM_ALL)
# Every folder includes the others' headers from these roots ("host/env.h", "wii/os.h", "alchemy/shared/..."). The
# translated game code must not see them (arkeyan_translated_code, cmake/Quality.cmake).
include_directories(common consoles engines)
if(NOT ARKEYAN_UWP)
    add_subdirectory(tools/recompilers/xexdump)
    add_subdirectory(tools/abi)
    add_subdirectory(tools/recompilers/armrecomp)
    # The translated samples run on the build machine; their code needs clang's builtins.
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND NOT CMAKE_CROSSCOMPILING)
        add_subdirectory(tools/recompilers/xenonrecomp)
    endif()
    add_subdirectory(tools/arkeyan-builder)
    add_subdirectory(tools/wiiu)
    arkeyan_quality(xexdump)
    arkeyan_quality(Arkeyan-Builder)
endif()
# tools/prepare_game.sh builds the host tools (XenonRecomp, xexdump) with ARKEYAN_TOOLS_ONLY, before ppc/ exists; so does
# tools/make_kit.sh (Arkeyan-Builder).
option(ARKEYAN_TOOLS_ONLY "Configure only the host tools (XenonRecomp, xexdump); ppc/ is not needed" OFF)
if(ARKEYAN_TOOLS_ONLY)
    include(cmake/art_reader.cmake) # Arkeyan-Builder links ArkeyanArtReader
    arkeyan_quality(ArkeyanArtReader)
    arkeyan_quality(ArkeyanHostFiles)
    return()
endif()
# The translated game code; tools/make_kit.sh points it at a game-free stub to build the player kit's runtime.
set(ARKEYAN_PPC_DIR ${CMAKE_SOURCE_DIR}/private/${ARKEYAN_GAME}/ppc CACHE PATH "XenonRecomp output (ppc_*.cpp/h, shader_cache.cpp)")
option(ARKEYAN_NETPLAY_TRACE "Trace host-sourced translated guest loads" OFF)
if(NOT ARKEYAN_TESTS_ONLY)
    if(NOT ARKEYAN_PPC_LIBRARY AND NOT EXISTS ${ARKEYAN_PPC_DIR}/ppc_func_mapping.cpp)
        message(FATAL_ERROR "The game code is not translated: no ppc_func_mapping.cpp in ${ARKEYAN_PPC_DIR}. "
                            "Translate ${ARKEYAN_GAME} first (docs/getting-started/building-and-playing.md).")
    endif()
    add_subdirectory(ArkeyanRecompLib)
    # Unread by the game code, but part of the player's compile command (the kit's compile.args), whose freshness key
    # would otherwise compile every install's game code again.
    get_target_property(ARKEYAN_PPC_IMPORTED ArkeyanRecompLib IMPORTED)
    if(NOT ARKEYAN_PPC_IMPORTED)
        target_compile_definitions(ArkeyanRecompLib PRIVATE ARKEYAN_GAME_ID="${ARKEYAN_GAME}")
        if(ARKEYAN_NETPLAY_TRACE)
            target_compile_options(ArkeyanRecompLib PRIVATE "SHELL:-include \"${CMAKE_SOURCE_DIR}/runtime/netplay/trace_macros.h\"")
        endif()
    elseif(ARKEYAN_NETPLAY_TRACE)
        message(FATAL_ERROR "ARKEYAN_NETPLAY_TRACE requires compiling translated code, without ARKEYAN_PPC_LIBRARY")
    endif()
endif()
set(ARKEYAN_PARTS ${CMAKE_SOURCE_DIR}/consoles/xbox360/tests.cmake ${CMAKE_SOURCE_DIR}/consoles/wii/wii.cmake ${CMAKE_SOURCE_DIR}/engines/alchemy/tests.cmake
    ${CMAKE_SOURCE_DIR}/games/spyros-adventure/tests.cmake ${CMAKE_SOURCE_DIR}/games/giants/tests.cmake
    ${CMAKE_SOURCE_DIR}/tests/tests.cmake)
# The runtime is built into build/ArkeyanRuntime/: the executable, the bundle and the test paths keep their names.
add_subdirectory(runtime ArkeyanRuntime)
target_sources(ArkeyanNetplayTransport PRIVATE runtime/netplay/net_sim.cpp)
add_executable(ArkeyanNetSimTest runtime/netplay/net_sim_test.cpp)
target_link_libraries(ArkeyanNetSimTest PRIVATE ArkeyanNetplayTransport)
set_target_properties(ArkeyanNetSimTest PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ArkeyanRuntime)
arkeyan_add_tests(ArkeyanNetSimTest)

# A kit's target named as games/*/<id>/game.txt says the player's program is (macOS: its bundle).
function(arkeyan_installed_name target id)
    arkeyan_game_dir(folder ${id})
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${folder}/game.txt)
    file(STRINGS ${folder}/game.txt name REGEX "^runtime=")
    file(STRINGS ${folder}/game.txt version REGEX "^version=")
    string(REPLACE "runtime=" "" name "${name}")
    string(REPLACE "version=" "" version "${version}")
    set_target_properties(${target} PROPERTIES OUTPUT_NAME "${name}")
    if(APPLE)
        set(ARKEYAN_MACOS_MINIMUM ${CMAKE_OSX_DEPLOYMENT_TARGET})
        if(NOT ARKEYAN_MACOS_MINIMUM)
            execute_process(COMMAND sw_vers -productVersion OUTPUT_VARIABLE ARKEYAN_MACOS_MINIMUM OUTPUT_STRIP_TRAILING_WHITESPACE)
            string(REGEX REPLACE "^([0-9]+).*" "\\1.0" ARKEYAN_MACOS_MINIMUM "${ARKEYAN_MACOS_MINIMUM}")
        endif()
        # Info.plist.in reads it when the bundle is generated, from the target's folder.
        set(ARKEYAN_MACOS_MINIMUM ${ARKEYAN_MACOS_MINIMUM} PARENT_SCOPE)
        set_target_properties(${target} PROPERTIES
            MACOSX_BUNDLE TRUE
            MACOSX_BUNDLE_INFO_PLIST ${CMAKE_SOURCE_DIR}/resources/macos/Info.plist.in
            MACOSX_BUNDLE_BUNDLE_NAME "${name}"
            MACOSX_BUNDLE_GUI_IDENTIFIER org.arkeyan.${id}
            MACOSX_BUNDLE_SHORT_VERSION_STRING "${version}"
            MACOSX_BUNDLE_BUNDLE_VERSION "${version}"
            MACOSX_BUNDLE_ICON_FILE ArkeyanRuntime.icns)
    endif()
endfunction()

arkeyan_build_id(${CMAKE_SOURCE_DIR}/runtime/host/log.cpp) # the Wii, Android and 3DS programs, made in this folder

# The Wii host (docs/runtime/wii/), built when a Wii game's translation is given: SuperChargers Racing's for now
# (games/racing/racing/README.md), not one of ARKEYAN_GAME's yet.
set(ARKEYAN_WII_PPC_DIR "" CACHE PATH "XenonRecomp output of the Wii game (private/racing/ppc): builds ArkeyanWiiRuntime")
if(ARKEYAN_WII_PPC_DIR)
    file(GLOB ARKEYAN_WII_PPC_SOURCES CONFIGURE_DEPENDS ${ARKEYAN_WII_PPC_DIR}/ppc_recomp.*.cpp)
    add_library(ArkeyanWiiRecompLib STATIC ${ARKEYAN_WII_PPC_SOURCES} ${ARKEYAN_WII_PPC_DIR}/ppc_func_mapping.cpp)
    arkeyan_translated_code(ArkeyanWiiRecompLib)
    target_include_directories(ArkeyanWiiRecompLib SYSTEM PUBLIC ${ARKEYAN_WII_PPC_DIR}
        ${CMAKE_SOURCE_DIR}/thirdparty/XenonRecomp/thirdparty/simde)
    target_compile_options(ArkeyanWiiRecompLib PRIVATE -fno-strict-aliasing -Wno-unused-label -Wno-unused-variable)
    # The stores to the write-gather pipe go to the host's GX FIFO (consoles/wii/gather_pipe.h).
    target_compile_options(ArkeyanWiiRecompLib PRIVATE -include ${CMAKE_SOURCE_DIR}/consoles/wii/gather_pipe.h)
    add_executable(ArkeyanWiiRuntime consoles/wii/main.cpp consoles/wii/os.cpp consoles/wii/threads.cpp
        consoles/wii/ios_calls.cpp consoles/wii/ios_devices.cpp consoles/wii/ios_disc.cpp consoles/wii/ios_nand.cpp
        consoles/wii/timers.cpp consoles/wii/audio.cpp runtime/host/local_portal.cpp
        common/host/figures/figure_data.cpp common/host/collection/datadir.cpp runtime/write_watch.cpp
        runtime/kernel/guest_format.cpp runtime/host/log.cpp
        games/racing/racing/hooks.cpp games/racing/racing/glyphs.cpp)
    target_include_directories(ArkeyanWiiRuntime PRIVATE runtime games/racing/racing)
    # The game's ppc_context.h first: XenonUtils (byteswap.h, for memory.h) has its own.
    target_include_directories(ArkeyanWiiRuntime SYSTEM BEFORE PRIVATE ${ARKEYAN_WII_PPC_DIR})
    target_include_directories(ArkeyanWiiRuntime SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/XenonRecomp/XenonUtils)
    target_compile_definitions(ArkeyanWiiRuntime PRIVATE ARKEYAN_GAME_ID="racing" ARKEYAN_VERSION="${PROJECT_VERSION}")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        # memory.h needs XenonUtils' byteswap.h before the C library's header with the same name.
        target_compile_options(ArkeyanWiiRuntime PRIVATE "SHELL:-iquote ${ARKEYAN_XENON_UTILS}")
    endif()
    # The Toy Box (ArkeyanToybox, through ArkeyanWiiGpu) then its offline defaults (ArkeyanToyboxHost), in that order.
    target_link_libraries(ArkeyanWiiRuntime PRIVATE ArkeyanWiiGpu ArkeyanLocalPortal ArkeyanWii ArkeyanWiiRecompLib ArkeyanRecompGpu
        ArkeyanToybox ArkeyanToyboxHost ArkeyanHostFiles)
    # Its window's title, as an Xbox game's: the name and the version of games/racing/racing/game.txt.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/games/racing/racing/game.txt)
    file(STRINGS ${CMAKE_SOURCE_DIR}/games/racing/racing/game.txt wii_name REGEX "^name=")
    file(STRINGS ${CMAKE_SOURCE_DIR}/games/racing/racing/game.txt wii_title_version REGEX "^version=")
    string(REPLACE "name=" "" wii_name "${wii_name}")
    string(REPLACE "version=" "" wii_title_version "${wii_title_version}")
    set_source_files_properties(consoles/wii/main.cpp PROPERTIES
        COMPILE_DEFINITIONS "ARKEYAN_WINDOW_TITLE=\"${wii_name} Wii-${wii_title_version}\"")
    if(ARKEYAN_KIT_BUILD)
        arkeyan_installed_name(ArkeyanWiiRuntime racing)
    endif()
    if(WIN32) # UTF-8 paths: without it a folder with an accent or Cyrillic in its name is not found
        target_sources(ArkeyanWiiRuntime PRIVATE runtime/platform/win32/SSARecomp.rc)
    endif()
    arkeyan_quality(ArkeyanWiiRuntime)
    arkeyan_crash_names(ArkeyanWiiRuntime)
endif()

# The Android host (docs/runtime/android_guest/): an Android game's own ARM library, translated by tools/recompilers/armrecomp.
set(ARKEYAN_ANDROID_GUEST_SOURCES consoles/mobile/guest.cpp consoles/mobile/libc.cpp
    consoles/mobile/threads.cpp consoles/mobile/files.cpp consoles/mobile/jni.cpp
    consoles/mobile/ndk.cpp consoles/mobile/input.cpp common/host/art/etc1.cpp
    consoles/mobile/opensl.cpp consoles/mobile/text.cpp consoles/mobile/process.cpp
    consoles/mobile/signals.cpp consoles/mobile/preferences.cpp
    consoles/mobile/fmod_java.cpp
    consoles/mobile/mono_aot.cpp
    consoles/mobile/zlib.cpp runtime/host/pause.cpp)
function(arkeyan_android_guest target)
    target_include_directories(${target} PRIVATE runtime consoles/mobile)
    target_include_directories(${target} SYSTEM PRIVATE tools/recompilers/armrecomp)
    target_compile_options(${target} PRIVATE -fno-strict-aliasing)
    target_link_libraries(${target} PRIVATE ArkeyanHostFiles ArkeyanMiniz)
    if(WIN32)
        target_link_libraries(${target} PRIVATE synchronization)
    endif()
    arkeyan_quality(${target})
endfunction()
add_executable(ArkeyanAndroidLaunchTest consoles/mobile/launch_test.cpp consoles/mobile/launch.cpp)
arkeyan_android_guest(ArkeyanAndroidLaunchTest)
add_test(NAME ArkeyanAndroidLaunchTest COMMAND ArkeyanAndroidLaunchTest ${CMAKE_BINARY_DIR}/android_launch_test)
set_tests_properties(ArkeyanAndroidLaunchTest PROPERTIES TIMEOUT 60)
add_executable(ArkeyanPadPointerTest consoles/mobile/pad_pointer_test.cpp)
arkeyan_add_tests(ArkeyanPadPointerTest)
add_executable(ArkeyanFingersTest consoles/mobile/fingers_test.cpp)
arkeyan_add_tests(ArkeyanFingersTest)
add_executable(ArkeyanPortalControllerTest consoles/mobile/portal_controller_test.cpp
    consoles/mobile/portal_controller.cpp runtime/host/portal_toys.cpp runtime/host/portal_emulated.cpp
    runtime/host/portal_identity.cpp common/host/figures/figure_data.cpp)
target_include_directories(ArkeyanPortalControllerTest PRIVATE runtime consoles/mobile)
target_link_libraries(ArkeyanPortalControllerTest PRIVATE SDL3::SDL3-static)
arkeyan_add_tests(ArkeyanPortalControllerTest)
if(TARGET ArkeyanArmRecompSampleCode)
    set(ARKEYAN_ARM_SAMPLE ${CMAKE_BINARY_DIR}/tools/recompilers/armrecomp/library)
    add_executable(ArkeyanAndroidGuestTest consoles/mobile/android_guest_test.cpp ${ARKEYAN_ANDROID_GUEST_SOURCES})
    target_link_libraries(ArkeyanAndroidGuestTest PRIVATE ArkeyanArmRecompSampleCode)
    add_dependencies(ArkeyanAndroidGuestTest ArkeyanArmRecompSampleCode)
    arkeyan_android_guest(ArkeyanAndroidGuestTest)
    add_test(NAME ArkeyanAndroidGuestTest COMMAND ArkeyanAndroidGuestTest ${ARKEYAN_ARM_SAMPLE}/image.bin
        ${CMAKE_BINARY_DIR}/android_guest_test)
    set_tests_properties(ArkeyanAndroidGuestTest PROPERTIES TIMEOUT 120)
endif()

# The Android games (games/*/<id>/README.md), each built when its translation is given; not among ARKEYAN_GAME's yet.
add_executable(ArkeyanBattlegroundsOfflineTest consoles/mobile/offline_test.cpp consoles/mobile/offline.cpp)
target_include_directories(ArkeyanBattlegroundsOfflineTest PRIVATE runtime)
target_link_libraries(ArkeyanBattlegroundsOfflineTest PRIVATE ArkeyanHostFiles)
arkeyan_add_tests(ArkeyanBattlegroundsOfflineTest)
add_executable(ArkeyanLostIslandsFrameRateTest games/lost-islands/lostislands/frame_rate_test.cpp)
arkeyan_add_tests(ArkeyanLostIslandsFrameRateTest)
function(arkeyan_android_game target id)
    string(TOUPPER ARKEYAN_${id}_ARM_DIR dir)
    set(${dir} "" CACHE PATH "ArkeyanArmRecomp output of ${id} (private/${id}/arm)")
    if(NOT ${dir})
        return()
    endif()
    file(GLOB translated CONFIGURE_DEPENDS ${${dir}}/arm_recomp.*.cpp)
    add_library(${target}Code STATIC ${translated} ${${dir}}/arm_func_mapping.cpp)
    arkeyan_translated_code(${target}Code)
    target_include_directories(${target}Code PRIVATE ${${dir}} tools/recompilers/armrecomp)
    target_compile_options(${target}Code PRIVATE -ffp-contract=off -fno-strict-aliasing -w)
    arkeyan_game_dir(folder ${id})
    set(sources consoles/mobile/main.cpp consoles/mobile/window.cpp
        consoles/mobile/gles.cpp consoles/mobile/launch.cpp consoles/mobile/sound.cpp
        consoles/mobile/overlay.cpp consoles/mobile/portal.cpp runtime/host/local_portal.cpp
        consoles/mobile/portal_controller.cpp consoles/mobile/portal_controller_library.cpp
        runtime/write_watch.cpp runtime/host/launcher_config.cpp runtime/host/log.cpp ${ARKEYAN_ANDROID_GUEST_SOURCES}
        ${folder}/hooks.cpp consoles/mobile/bedrock.cpp consoles/mobile/offline.cpp)
    # Android: the game's APK loads it as libgame.so, SDL's activity calls its SDL_main (main.cpp).
    if(ANDROID)
        add_library(${target} SHARED ${sources})
        set_target_properties(${target} PROPERTIES OUTPUT_NAME game)
    else()
        add_executable(${target} ${sources})
    endif()
    foreach(part frame_rate toy_link)
        if(EXISTS ${folder}/${part}.cpp)
            target_sources(${target} PRIVATE ${folder}/${part}.cpp)
        endif()
    endforeach()
    # The Toy Box, then its offline defaults, in that order. overlay.cpp stands for the Xbox host's renderer.
    target_link_libraries(${target} PRIVATE ${target}Code ArkeyanToybox ArkeyanToyboxHost ArkeyanLocalPortal
        SDL3::SDL3-static)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${folder}/game.txt)
    file(STRINGS ${folder}/game.txt version REGEX "^version=")
    string(REPLACE "version=" "" version "${version}")
    target_compile_definitions(${target} PRIVATE ARKEYAN_GAME_ID="${id}" ARKEYAN_GAME_VERSION="${version}"
        ARKEYAN_VERSION="${PROJECT_VERSION}" SDL_USE_BUILTIN_OPENGL_DEFINITIONS) # no system GLES headers
    arkeyan_android_guest(${target})
    arkeyan_crash_names(${target})
    if(ARKEYAN_KIT_BUILD)
        arkeyan_installed_name(${target} ${id})
        if(APPLE) # the plist reads it in this folder's scope
            set(ARKEYAN_MACOS_MINIMUM ${ARKEYAN_MACOS_MINIMUM} PARENT_SCOPE)
        endif()
    endif()
endfunction()
arkeyan_android_game(ArkeyanBattlegrounds battlegrounds)
arkeyan_android_game(ArkeyanLostIslands lostislands)
arkeyan_android_game(ArkeyanCloudPatrol cloudpatrol)

add_library(ArkeyanNetplay STATIC runtime/netplay/clock.cpp runtime/netplay/delivery.cpp runtime/netplay/events.cpp runtime/netplay/inputs.cpp
    runtime/netplay/state_hash.cpp runtime/netplay/scheduler.cpp runtime/netplay/trace.cpp)
target_include_directories(ArkeyanNetplay PUBLIC ${CMAKE_SOURCE_DIR}/runtime)
arkeyan_quality(ArkeyanNetplay)
target_sources(ArkeyanRuntime PRIVATE consoles/xbox360/netplay/runtime.cpp)
target_link_libraries(ArkeyanRuntime PRIVATE ArkeyanNetplay)
if(ARKEYAN_NETPLAY_TRACE)
    target_compile_definitions(ArkeyanRuntime PRIVATE ARKEYAN_NETPLAY_TRACE=1)
    target_compile_definitions(ArkeyanNetplay PRIVATE ARKEYAN_NETPLAY_TRACE=1)
endif()
foreach(target ArkeyanAchievementsKernelTest ArkeyanGuestThreadTest)
    if(TARGET ${target})
        target_link_libraries(${target} PRIVATE ArkeyanNetplay)
    endif()
endforeach()
add_executable(ArkeyanNetplayTest runtime/netplay/netplay_test.cpp)
add_executable(ArkeyanSchedulerTest runtime/netplay/scheduler_test.cpp)
add_executable(ArkeyanTraceTest runtime/netplay/trace_test.cpp)
target_link_libraries(ArkeyanTraceTest PRIVATE ArkeyanNetplay)
set_target_properties(ArkeyanTraceTest PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ArkeyanRuntime)
target_link_libraries(ArkeyanSchedulerTest PRIVATE ArkeyanNetplay)
set_target_properties(ArkeyanSchedulerTest PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ArkeyanRuntime)
target_link_libraries(ArkeyanNetplayTest PRIVATE ArkeyanNetplay)
set_target_properties(ArkeyanNetplayTest PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/ArkeyanRuntime)

# Our own targets only. ArkeyanRecompLib (generated code), thirdparty/, imgui and ArkeyanXenonUtils are left alone.
arkeyan_quality(ArkeyanRuntime)
foreach(target ArkeyanRecompGpu ArkeyanRecompGpuTest ArkeyanDisplayCheck ArkeyanArtReader ArkeyanHostFiles ArkeyanTexturePackTest ArkeyanRuntimeLauncherTest ArkeyanGameDataTest ArkeyanFileListTest ArkeyanPortablePackTest ArkeyanVfsTest
        ArkeyanRvzTest ArkeyanCtrTest ArkeyanWii ArkeyanWiiPortalHid ArkeyanWiiTest ArkeyanWiiAudioOutTest ArkeyanGxFifoTest ArkeyanGxThreadTest ArkeyanGxTextureTest ArkeyanGxVertexTest ArkeyanWiiRemoteTest ArkeyanWiiGlyphsTest ArkeyanWiiHidTest ArkeyanGxEfbTest ArkeyanGxRasterTest ArkeyanProgressTest ArkeyanAchievementsKernelTest ArkeyanGuestThreadTest)
    if(TARGET ${target})
        arkeyan_quality(${target})
    endif()
endforeach()
# The tests that build by default and need no argument (the others run from tools/test_all.sh with a disc or a scratch folder).
arkeyan_add_tests(ArkeyanRvzTest ArkeyanPlaceSwapTest ArkeyanCtrTest ArkeyanWiiTest ArkeyanAxMixTest ArkeyanWiiAudioOutTest ArkeyanGxFifoTest ArkeyanGxThreadTest ArkeyanGxTextureTest ArkeyanGxVertexTest ArkeyanWiiRemoteTest ArkeyanWiiGlyphsTest ArkeyanWiiHidTest ArkeyanWiiPortalSessionTest ArkeyanWiiToyboxTest ArkeyanGxEfbTest ArkeyanGxRasterTest ArkeyanTraceTest ArkeyanSchedulerTest ArkeyanNetplayTest ArkeyanFloatRulesTest ArkeyanInflateSplitTest ArkeyanSettingsTest ArkeyanSharedCollectionTest ArkeyanUwpSettingsTest ArkeyanGameOptionsTest ArkeyanAudioDeviceTest ArkeyanPortalTest ArkeyanPortalAdpcmTest ArkeyanPortalHidReportTest ArkeyanPortalUsbTest ArkeyanPortalSpeakerTest ArkeyanSpeakersTest ArkeyanAudioReserveTest ArkeyanPortalAsyncTest ArkeyanPortalToysTest ArkeyanFigureTest ArkeyanArtTest ArkeyanUnityAssetsTest ArkeyanCollectionTest ArkeyanPictureLookupTest ArkeyanDatadirTest
    ArkeyanSavesTest ArkeyanGuestFormatTest ArkeyanVersionResourceTest ArkeyanRenderScaleTest ArkeyanPackSamplingTest ArkeyanUpscaleTest ArkeyanFrameGenTest ArkeyanSwapChainRecoveryTest ArkeyanGpuBackendTest ArkeyanNoGpuTest ArkeyanFrameLimiterTest ArkeyanAddressProtectTest ArkeyanFreeVirtualTest ArkeyanPageStatesTest ArkeyanGuestHeapTest ArkeyanGuestHeapModelTest ArkeyanMemoryGuardTest ArkeyanStallWatchTest ArkeyanFrameRateFallbackTest ArkeyanYieldBackOffTest ArkeyanContentAsideTest ArkeyanPresentModeTest ArkeyanPresentRectTest ArkeyanRangeHashTest ArkeyanIndexConvertTest ArkeyanPipelineWaitTest ArkeyanClockTest ArkeyanCrashSymbolsTest ArkeyanHeapViewTest ArkeyanVulkanSupportTest ArkeyanShaderGroupTest ArkeyanBlockTexturesTest ArkeyanConstantOffsetsTest ArkeyanWriteWatchTest ArkeyanReadFullyTest ArkeyanTiledDepthTest ArkeyanAutoScaleTest ArkeyanFirstFrameTest
    ArkeyanThunkSlotTest ArkeyanGuestLayoutTest ArkeyanVertexPairsTest ArkeyanFrameAnchorTest ArkeyanMrtAliasTest ArkeyanTargetWritesTest ArkeyanFloatScanTest ArkeyanStepPacerTest ArkeyanRingCursorTest ArkeyanSpinWaitTest ArkeyanRingRegistersTest ArkeyanUltrawideTest ArkeyanCommandsTest ArkeyanInputTest ArkeyanMouseTest ArkeyanTouchTest ArkeyanSsaMenuTest ArkeyanSsaPlayerTextTest ArkeyanSsaPlayerRingTest ArkeyanSsaCoopPullTest ArkeyanSsaHudEdgeTest ArkeyanAlchemyMenuTest ArkeyanJuiceMenuTest ArkeyanGuiMenuTest ArkeyanHeroPositionTest ArkeyanWindowSizeTest ArkeyanSecondScreenTest ArkeyanToyboxLookTest ArkeyanImguiSoftwareTest ArkeyanToyboxInPlayTest ArkeyanToyboxRealCopyTest ArkeyanToyboxPutOnTest ArkeyanPauseTest ArkeyanToyboxSplitIconTest ArkeyanToyboxOnlineBannerTest ArkeyanToyboxStripTest ArkeyanToyboxNameRowTest ArkeyanToyboxStatsRowsTest ArkeyanToyboxCreationRowsTest ArkeyanToyboxSheetTest ArkeyanToyboxKeyMaskTest ArkeyanToyboxOwnerTest ArkeyanToyboxWheelKeysTest ArkeyanToyboxWheelStickTest ArkeyanToyboxPadBindingsTest ArkeyanPlayerDevicesTest ArkeyanActiveDeviceTest
    ArkeyanToyboxSwapTest ArkeyanToyboxGridTest ArkeyanToyboxTrapTest ArkeyanToyboxVersionGameTest ArkeyanToyboxAddListTest ArkeyanToyboxSwapHalvesTest ArkeyanGlyphModelsTest ArkeyanProfilesTest ArkeyanXamNotifyTest ArkeyanPromptTextTest ArkeyanToyboxLinkTest ArkeyanRoomLinkTest ArkeyanPortalScriptTest ArkeyanZoneNameTest ArkeyanLevelRedirectTest ArkeyanLiveBlocksTest ArkeyanNightmareGateTest ArkeyanCheatRulesTest ArkeyanDialogueSkipTest ArkeyanLevelCompleteTest ArkeyanFrameDrawnTest ArkeyanCompleteSaveTest ArkeyanAlchemyCompleteSaveTest ArkeyanAlchemyDialogueSkipTest ArkeyanToyTrackersTest ArkeyanAlchemyLanguageTest_swapforce ArkeyanAlchemyLanguageTest_superchargers
    ArkeyanBinkFrameTest ArkeyanBinkDisplayTest ArkeyanPresenceTest ArkeyanChestsTest ArkeyanSdlHintsTest ArkeyanPadKeyTest ArkeyanPadTwinTest ArkeyanAndroidDeviceTest ArkeyanReportTest)
# The rasteriser test draws every case at one and several threads: minutes under the sanitizers in an emulated job.
if(TARGET ArkeyanGxRasterTest)
    set_tests_properties(ArkeyanGxRasterTest PROPERTIES TIMEOUT 900)
endif()
# Waits that sleep to their deadline, and the texture slots a pixel shader reads.
arkeyan_add_tests(ArkeyanTimedWaitTest ArkeyanShaderSamplersTest)
# Timing checks that miss their deadlines beside other tests: alone when ctest runs in parallel (tools/ci/job.sh).
foreach(test ArkeyanAxMixTest ArkeyanPresenceTest ArkeyanRingRegistersTest ArkeyanPortalAsyncTest)
    if(TEST ${test})
        set_tests_properties(${test} PROPERTIES RUN_SERIAL ON)
    endif()
endforeach()
# The Wii U host (docs/runtime/wiiu/) and the 3DS host (docs/runtime/3ds/): those editions of the games.
if(NOT ANDROID)
    add_subdirectory(consoles/wiiu)
    add_subdirectory(consoles/3ds)
    arkeyan_3ds_game(ArkeyanSpyro3ds ssa_3ds)
    arkeyan_3ds_game(ArkeyanGiants3ds giants_3ds)
    arkeyan_3ds_game(ArkeyanSwapForce3ds swapforce_3ds)
    arkeyan_3ds_game(ArkeyanTrapTeam3ds trapteam_3ds)
    arkeyan_3ds_game(ArkeyanRacing3ds racing_3ds)
endif()
# Android runs its tests in an app, without the source tree the corpora are read from.
if(NOT ANDROID)
    add_subdirectory(tests/fuzz)
endif()
if(ARKEYAN_TESTS_ONLY)
    set_target_properties(ArkeyanRuntime ArkeyanRecompGpuTest PROPERTIES EXCLUDE_FROM_ALL ON)
    # Adapter tests use synthetic guest calls and do not require translated game code.
    if(EXISTS "${ARKEYAN_GAME_DIR}/tests/CMakeLists.txt")
        add_subdirectory(${ARKEYAN_GAME_DIR}/tests game-tests)
    endif()
endif()

# Android: the tests whose SDL calls need SDL's Java side, which only an app's process has (a missing file is looked up
# in the app's assets, audio goes through the activity): tools/android/runtime_test.sh runs them in the test app. So
# does ArkeyanWiiLaunchTest (runtime/CMakeLists.txt).
if(ANDROID)
    foreach(test ArkeyanArtTest ArkeyanCollectionTest ArkeyanFigureTest ArkeyanPictureLookupTest ArkeyanPortalTest
            ArkeyanToyboxAddListTest ArkeyanToyboxSwapHalvesTest ArkeyanToyboxTrapTest ArkeyanToyboxVersionGameTest ArkeyanWiiAudioOutTest
            ArkeyanWiiPortalSessionTest)
        if(TEST ${test})
            set_tests_properties(${test} PROPERTIES LABELS android_app)
        endif()
    endforeach()
endif()

set_tests_properties(ArkeyanGxFifoTest ArkeyanGxThreadTest PROPERTIES ENVIRONMENT "ARKEYAN_WII_GP_THREAD=1")
add_test(NAME ArkeyanGxFifoDirectTest COMMAND ArkeyanGxFifoTest)
set_tests_properties(ArkeyanGxFifoDirectTest PROPERTIES ENVIRONMENT "ARKEYAN_WII_GP_THREAD=0" TIMEOUT 120)
add_test(NAME ArkeyanGxQueueTest COMMAND ArkeyanGxThreadTest --queue-only)
set_tests_properties(ArkeyanGxQueueTest PROPERTIES TIMEOUT 120)
add_test(NAME ArkeyanGxRasterSyntheticTest COMMAND ArkeyanGxRasterTest --standalone)
add_test(NAME ArkeyanGxEfbSyntheticTest COMMAND ArkeyanGxEfbTest --standalone)
# The same cases as ArkeyanGxRasterTest, so its timeout.
set_tests_properties(ArkeyanGxRasterSyntheticTest PROPERTIES TIMEOUT 900)
set_tests_properties(ArkeyanGxEfbSyntheticTest PROPERTIES TIMEOUT 120)
