# Host OS services (memory, threads, faults, files): POSIX or Win32.
if(WIN32)
    set(ARKEYAN_PLATFORM_SOURCES platform/platform_win32.cpp)
    # Windows 10 (CreateFile2) in every target that links it, before any header (fmt forces <cstdlib> first on mingw).
    set_source_files_properties(platform/platform_win32.cpp PROPERTIES COMPILE_DEFINITIONS _WIN32_WINNT=0x0A00)
else()
    set(ARKEYAN_PLATFORM_SOURCES platform/platform_posix.cpp)
endif()

include(${CMAKE_SOURCE_DIR}/cmake/art_reader.cmake)

# Keep target names and bundle identifiers stable; player-visible names come from game.txt.
file(STRINGS "${ARKEYAN_GAME_DIR}/game.txt" ARKEYAN_RUNTIME_NAME REGEX "^runtime=")
string(REGEX REPLACE "^runtime=" "" ARKEYAN_RUNTIME_NAME "${ARKEYAN_RUNTIME_NAME}")
if(ARKEYAN_GAME STREQUAL "giants")
    set(ARKEYAN_BUNDLE_ID SGRecomp)
elseif(ARKEYAN_GAME STREQUAL "swapforce")
    set(ARKEYAN_BUNDLE_ID SSFRecomp)
elseif(ARKEYAN_GAME STREQUAL "trapteam")
    set(ARKEYAN_BUNDLE_ID TTRecomp)
elseif(ARKEYAN_GAME STREQUAL "superchargers")
    set(ARKEYAN_BUNDLE_ID SSCRecomp)
elseif(ARKEYAN_GAME STREQUAL "imaginators")
    set(ARKEYAN_BUNDLE_ID SIMRecomp)
else()
    set(ARKEYAN_BUNDLE_ID SSARecomp)
endif()
# Optional disc-derived icon family, generated locally by Arkeyan-Builder --icon-only. Never checked in.
set(ARKEYAN_GAME_ICON_DIR "${CMAKE_SOURCE_DIR}/private/${ARKEYAN_GAME}/icon" CACHE PATH "Local game_icon.png/.ico/.icns folder")

add_subdirectory(gpu)

# The game's zlib inflate runs as the host's (consoles/xbox360/inflate.cpp): loads are mostly inflating. miniz from the tree on every
# system, never a system zlib: the game keeps how much input each call took, so another inflate (macOS's or Linux's
# zlib) splits an online session with Windows (#347; ArkeyanInflateSplitTest).
set(ARKEYAN_MINIZ_DIR ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp/thirdparty/smol-v/testing/external/miniz)
# miniz (public domain): a library of its own, so our warning flags stay off it, and its directory is SYSTEM for the
# targets that include it.
add_library(ArkeyanMiniz STATIC ${ARKEYAN_MINIZ_DIR}/miniz.c)
target_compile_definitions(ArkeyanMiniz PRIVATE MINIZ_NO_STDIO MINIZ_NO_TIME MINIZ_NO_ARCHIVE_APIS MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
target_include_directories(ArkeyanMiniz SYSTEM INTERFACE ${ARKEYAN_MINIZ_DIR})

# The Xbox 360's program, ArkeyanRuntime: what the other consoles' targets below do not need.
include(${CMAKE_SOURCE_DIR}/consoles/xbox360/program.cmake)

# The Toy Box overlay: Dear ImGui (MIT) rasterized on the CPU by host/imgui_software.cpp (every platform, the Xbox
# too), with Outfit and Bungee built into the executable.
set(IMGUI_ROOT ${CMAKE_SOURCE_DIR}/thirdparty/imgui)
add_library(imgui STATIC ${IMGUI_ROOT}/imgui.cpp ${IMGUI_ROOT}/imgui_draw.cpp ${IMGUI_ROOT}/imgui_tables.cpp
    ${IMGUI_ROOT}/imgui_widgets.cpp)
target_include_directories(imgui PUBLIC ${IMGUI_ROOT})
# Outfit's variable font defaults to its Thin weight, which stb_truetype renders as is: the Toy Box uses static
# SemiBold and Bold instances (fontTools varLib.instancer wght=600/700 --update-name-table).
set(ARKEYAN_OUTFIT_BOLD ${CMAKE_SOURCE_DIR}/resources/toybox/fonts/Outfit-Bold.ttf)
set(ARKEYAN_OUTFIT_SEMIBOLD ${CMAKE_SOURCE_DIR}/resources/toybox/fonts/Outfit-SemiBold.ttf)
set(ARKEYAN_BUNGEE ${CMAKE_SOURCE_DIR}/resources/launcher/fonts/Bungee-Regular.ttf)
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/embedded_fonts.cpp
    COMMAND ${CMAKE_COMMAND} -DOUTFIT_BOLD=${ARKEYAN_OUTFIT_BOLD} -DOUTFIT_SEMIBOLD=${ARKEYAN_OUTFIT_SEMIBOLD} -DBUNGEE=${ARKEYAN_BUNGEE}
        -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/embedded_fonts.cpp -P ${CMAKE_SOURCE_DIR}/cmake/embed_fonts.cmake
    DEPENDS ${CMAKE_SOURCE_DIR}/cmake/embed_fonts.cmake ${ARKEYAN_OUTFIT_BOLD} ${ARKEYAN_OUTFIT_SEMIBOLD} ${ARKEYAN_BUNGEE}
    COMMENT "Embedding the Toy Box fonts")
# The button pictures' drawing and the embedded fonts, shared by the Toy Box and the Wii host's glyphs.
add_library(ArkeyanGlyphDraw STATIC host/glyph_draw.cpp host/stb_impl.cpp ${CMAKE_CURRENT_BINARY_DIR}/embedded_fonts.cpp)
target_include_directories(ArkeyanGlyphDraw PUBLIC .)
target_include_directories(ArkeyanGlyphDraw SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/stb
    ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp/thirdparty/xxHash)
target_link_libraries(ArkeyanGlyphDraw PRIVATE SDL3::SDL3-static)
arkeyan_quality(ArkeyanGlyphDraw)
# The Toy Box as a library, with the host pieces it uses (docs/runtime/host/figures.md, "Code"):
# every host links it. What it needs of the host (host/toybox_host.h) comes from that host, or from ArkeyanToyboxHost's
# offline defaults (no online session, no F3 menu, no game adapter); the Xbox host defines it all and links only
# ArkeyanToybox.
add_library(ArkeyanToybox STATIC host/toybox.cpp host/toybox/add_list.cpp host/toybox/draw.cpp host/toybox/grid.cpp
    host/toybox/menu.cpp host/toybox/model.cpp host/toybox/pad_bindings.cpp host/toybox/start_rows.cpp
    host/toybox/trap_villain.cpp host/toybox/version_game.cpp ${CMAKE_SOURCE_DIR}/common/host/toybox_link.cpp host/toybox_remote.cpp ${CMAKE_SOURCE_DIR}/common/host/toybox_socket.cpp
    host/room_link.cpp host/room_client.cpp
    host/imgui_software.cpp host/commands.cpp host/settings.cpp host/window_size.cpp host/pad_map.cpp host/mouse.cpp
    host/profiles.cpp host/collection/chests.cpp host/collection/presence.cpp host/portal_prompt.cpp host/portal_setup.cpp host/touch.cpp)
target_include_directories(ArkeyanToybox PUBLIC .)
# The collection, the art and the disc (ArkeyanHostFiles) come from the host: the Xbox host compiles its own.
target_link_libraries(ArkeyanToybox PUBLIC ArkeyanGlyphDraw ArkeyanRecompGpu ArkeyanNetplay fmt::fmt imgui SDL3::SDL3-static)
target_include_directories(ArkeyanToybox SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/stb)
if(WIN32)
    target_link_libraries(ArkeyanToybox PUBLIC ws2_32) # ${CMAKE_SOURCE_DIR}/common/host/toybox_socket.cpp
endif()
arkeyan_quality(ArkeyanToybox)
add_library(ArkeyanToyboxHost STATIC host/toybox_host/game.cpp host/toybox_host/gamemenu.cpp host/toybox_host/input.cpp
    host/toybox_host/language.cpp host/toybox_host/netplay.cpp host/toybox_host/profiles.cpp host/toybox_host/video.cpp)
# Headers only: a host names ArkeyanToybox first, then ArkeyanToyboxHost, so that a linker reading each library once
# finds the defaults after the Toy Box's calls to them.
target_include_directories(ArkeyanToyboxHost PRIVATE .)
target_link_libraries(ArkeyanToyboxHost PRIVATE SDL3::SDL3-static)
arkeyan_quality(ArkeyanToyboxHost)
# The Toy Box without the Xbox host, a fake portal in the test: ./ArkeyanToyboxLibraryTest
add_executable(ArkeyanToyboxLibraryTest host/toybox/library_test.cpp write_watch.cpp)
target_link_libraries(ArkeyanToyboxLibraryTest PRIVATE ArkeyanToybox ArkeyanToyboxHost ArkeyanRecompGpu ArkeyanHostFiles)
arkeyan_quality(ArkeyanToyboxLibraryTest)
arkeyan_add_tests(ArkeyanToyboxLibraryTest)

# CPU-only diagnostic overlay check; synthetic measurements, no GPU device or game is started.
add_executable(ArkeyanDebugScreenTest host/gamemenu_debug_test.cpp host/gamemenu_debug.cpp host/imgui_software.cpp
    gpu/frame_stats.cpp ${CMAKE_CURRENT_BINARY_DIR}/embedded_fonts.cpp)
target_include_directories(ArkeyanDebugScreenTest PRIVATE . ${CMAKE_SOURCE_DIR}/thirdparty/plume)
target_compile_definitions(ArkeyanDebugScreenTest PRIVATE ARKEYAN_VERSION="${PROJECT_VERSION}")
target_link_libraries(ArkeyanDebugScreenTest PRIVATE imgui SDL3::SDL3-static)
if(WIN32)
    target_compile_definitions(ArkeyanDebugScreenTest PRIVATE _WIN32_WINNT=0x0A00)
endif()

# The CPU ImGui renderer at a framebuffer scale (the Toy Box on high-density screens): ./ArkeyanImguiSoftwareTest
add_executable(ArkeyanImguiSoftwareTest host/imgui_software_test.cpp host/imgui_software.cpp)
target_include_directories(ArkeyanImguiSoftwareTest PRIVATE .)
target_link_libraries(ArkeyanImguiSoftwareTest PRIVATE imgui)

# Launcher checks without UI: ArkeyanRuntimeLauncherTest <game disc .iso> <scratch dir> [<damaged copy>...]
add_executable(ArkeyanRuntimeLauncherTest EXCLUDE_FROM_ALL host/launcher_test.cpp host/launcher.cpp host/launcher_games.cpp host/portable.cpp host/xex_title.cpp ${ARKEYAN_GAME_DIR}/info.cpp)
target_include_directories(ArkeyanRuntimeLauncherTest PRIVATE .)
target_link_libraries(ArkeyanRuntimeLauncherTest PRIVATE ArkeyanHostFiles ArkeyanXenonUtils fmt::fmt SDL3::SDL3-static)

# The F3 menu's Commands page on a scratch launcher.ini: keys, pad buttons, swaps, reset (no game data): ./ArkeyanCommandsTest
# The launcher.ini reader and writer come with ArkeyanRuntimeLauncherTest's sources (its test file aside).
get_target_property(ARKEYAN_COMMANDS_TEST_SOURCES ArkeyanRuntimeLauncherTest SOURCES)
list(REMOVE_ITEM ARKEYAN_COMMANDS_TEST_SOURCES host/launcher_test.cpp)
add_executable(ArkeyanCommandsTest host/commands_test.cpp host/commands.cpp host/settings.cpp host/window_size.cpp host/pad_map.cpp host/toybox/pad_bindings.cpp host/mouse.cpp
    ${ARKEYAN_COMMANDS_TEST_SOURCES})
target_include_directories(ArkeyanCommandsTest PRIVATE .)
target_link_libraries(ArkeyanCommandsTest PRIVATE ArkeyanHostFiles ArkeyanXenonUtils fmt::fmt SDL3::SDL3-static)

# The game log's Android device lines and the data root's folder there: ./ArkeyanAndroidDeviceTest
add_executable(ArkeyanAndroidDeviceTest host/android_device_test.cpp)
target_include_directories(ArkeyanAndroidDeviceTest PRIVATE .)
target_link_libraries(ArkeyanAndroidDeviceTest PRIVATE SDL3::Headers)
# The saved gamepad's key, shared with Arkeyan Launcher (Steam virtual pads, identical pads): ./ArkeyanPadKeyTest
add_executable(ArkeyanPadKeyTest ${CMAKE_SOURCE_DIR}/common/host/pad_key_test.cpp)
target_include_directories(ArkeyanPadKeyTest PRIVATE .)

# One pad SDL lists twice, through its MFi and HIDAPI drivers (#599): ./ArkeyanPadTwinTest
add_executable(ArkeyanPadTwinTest host/pad_twin_test.cpp)
target_include_directories(ArkeyanPadTwinTest PRIVATE .)
target_link_libraries(ArkeyanPadKeyTest PRIVATE SDL3::SDL3-static)
# The game's "Report a problem" file: launcher.ini's online values and folders hidden (no game data): ./ArkeyanReportTest
add_executable(ArkeyanReportTest host/report_test.cpp host/report.cpp ${CMAKE_SOURCE_DIR}/common/host/log_text.cpp ${CMAKE_SOURCE_DIR}/common/host/log_verdict.cpp)
target_include_directories(ArkeyanReportTest PRIVATE .)

# DDS reader and writer, content hash and texture pack index (no game data needed): ./ArkeyanTexturePackTest
add_executable(ArkeyanTexturePackTest EXCLUDE_FROM_ALL host/texture_pack_test.cpp host/dds.cpp host/texture_pack.cpp)
target_include_directories(ArkeyanTexturePackTest PRIVATE . ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp/thirdparty/xxHash)
target_link_libraries(ArkeyanTexturePackTest PRIVATE ArkeyanArtReader)

# The guest's printf (flags, width, precision, the Microsoft conversions; no game data needed): ./ArkeyanGuestFormatTest
add_executable(ArkeyanGuestFormatTest kernel/guest_format_test.cpp kernel/guest_format.cpp)
target_include_directories(ArkeyanGuestFormatTest PRIVATE .)
target_link_libraries(ArkeyanGuestFormatTest PRIVATE ArkeyanXenonUtils)

# Physical pad shortcuts, deterministic timing and remap targets (no game data).
add_executable(ArkeyanToyboxPadBindingsTest host/toybox/pad_bindings_test.cpp host/toybox/pad_bindings.cpp host/pad_map.cpp)
target_include_directories(ArkeyanToyboxPadBindingsTest PRIVATE .)

# Which player the keyboard and each gamepad drive ([input] device): ./ArkeyanPlayerDevicesTest
add_executable(ArkeyanPlayerDevicesTest host/player_devices_test.cpp host/player_devices.cpp)
target_include_directories(ArkeyanPlayerDevicesTest PRIVATE .)

# Automatic input: the last device used is the one read (host/active_device.h): ./ArkeyanActiveDeviceTest
add_executable(ArkeyanActiveDeviceTest host/active_device_test.cpp host/active_device.cpp)
target_include_directories(ArkeyanActiveDeviceTest PRIVATE .)

# The in-game interface's toast motion and F3 menu layout (host/toybox/look.h): ./ArkeyanToyboxLookTest
add_executable(ArkeyanToyboxLookTest host/toybox/look_test.cpp)
target_include_directories(ArkeyanToyboxLookTest PRIVATE .)

# When an ask for a seat may mark its figure out of health (host/toybox/in_play.h): ./ArkeyanToyboxInPlayTest
add_executable(ArkeyanToyboxInPlayTest host/toybox/in_play_test.cpp)
target_include_directories(ArkeyanToyboxInPlayTest PRIVATE .)

# The copies of real toys in the Toy Box: the side the question focuses, one question at a time (host/toybox/real_copy.h): ./ArkeyanToyboxRealCopyTest
add_executable(ArkeyanToyboxRealCopyTest host/toybox/real_copy_test.cpp)
target_include_directories(ArkeyanToyboxRealCopyTest PRIVATE .)

# A guest clock through the Toy Box's pause (host/pause.h): ./ArkeyanPauseTest
add_executable(ArkeyanPauseTest host/pause_test.cpp)
target_include_directories(ArkeyanPauseTest PRIVATE .)
# Which refusal a seat gives a card, for the toast and the seats a drag greys out (host/toybox/put_on.h): ./ArkeyanToyboxPutOnTest
add_executable(ArkeyanToyboxPutOnTest host/toybox/put_on_test.cpp)
target_include_directories(ArkeyanToyboxPutOnTest PRIVATE .)
# The cut of a swapper's corner icon between its two elements (host/toybox/split_icon.h): ./ArkeyanToyboxSplitIconTest
add_executable(ArkeyanToyboxSplitIconTest host/toybox/split_icon_test.cpp)
target_include_directories(ArkeyanToyboxSplitIconTest PRIVATE .)
# What the game shows of an online session, banner and chip (host/toybox/online_banner.h): ./ArkeyanToyboxOnlineBannerTest
add_executable(ArkeyanToyboxOnlineBannerTest host/toybox/online_banner_test.cpp)
target_include_directories(ArkeyanToyboxOnlineBannerTest PRIVATE .)
target_link_libraries(ArkeyanToyboxOnlineBannerTest PRIVATE ArkeyanNetplay)

# The section strip's chips wrapping onto rows (host/toybox/strip.h): ./ArkeyanToyboxStripTest
add_executable(ArkeyanToyboxStripTest host/toybox/strip_test.cpp)
target_include_directories(ArkeyanToyboxStripTest PRIVATE .)

# A card's name line: the element icon, the name, the type icon, centred (host/toybox/name_row.h): ./ArkeyanToyboxNameRowTest
add_executable(ArkeyanToyboxNameRowTest host/toybox/name_row_test.cpp)
target_include_directories(ArkeyanToyboxNameRowTest PRIVATE .)

# The F3 menu's settings for the next start (host/toybox/start_rows.h): ./ArkeyanStartRowsTest
add_executable(ArkeyanStartRowsTest host/toybox/start_rows_test.cpp host/toybox/start_rows.cpp host/window_size.cpp)
target_include_directories(ArkeyanStartRowsTest PRIVATE .)
arkeyan_add_tests(ArkeyanStartRowsTest)

# The Edit screen's rows, upgrades inline, typed numbers (host/toybox/stats_rows.h): ./ArkeyanToyboxStatsRowsTest
add_executable(ArkeyanToyboxStatsRowsTest host/toybox/stats_rows_test.cpp)
target_include_directories(ArkeyanToyboxStatsRowsTest PRIVATE .)

# A creation crystal's Edit rows, the rest under Advanced (host/toybox/creation_rows.h): ./ArkeyanToyboxCreationRowsTest
add_executable(ArkeyanToyboxCreationRowsTest host/toybox/creation_rows_test.cpp)
target_include_directories(ArkeyanToyboxCreationRowsTest PRIVATE .)

# The figure sheet's actions, as Arkeyan Launcher's (host/toybox/sheet.h): ./ArkeyanToyboxSheetTest
add_executable(ArkeyanToyboxSheetTest host/toybox/sheet_test.cpp)
target_include_directories(ArkeyanToyboxSheetTest PRIVATE .)

# The keys the game's bindings see around the Toy Box and the F3 menu (host/toybox/key_mask.h): ./ArkeyanToyboxKeyMaskTest
add_executable(ArkeyanToyboxKeyMaskTest host/toybox/key_mask_test.cpp)
target_include_directories(ArkeyanToyboxKeyMaskTest PRIVATE .)
target_link_libraries(ArkeyanToyboxKeyMaskTest PRIVATE SDL3::SDL3-static)

# Who drives the overlay when two players share the screen (host/toybox/owner.h): ./ArkeyanToyboxOwnerTest
add_executable(ArkeyanToyboxOwnerTest host/toybox/owner_test.cpp)
target_include_directories(ArkeyanToyboxOwnerTest PRIVATE .)

# The stick keys aiming the quick swap wheel (host/toybox/wheel_keys.h): ./ArkeyanToyboxWheelKeysTest
add_executable(ArkeyanToyboxWheelKeysTest host/toybox/wheel_keys_test.cpp)
target_include_directories(ArkeyanToyboxWheelKeysTest PRIVATE .)
target_link_libraries(ArkeyanToyboxWheelKeysTest PRIVATE SDL3::SDL3-static)

# The pad's stick aiming the quick swap wheel, its release a cancel (host/toybox/wheel_stick.h): ./ArkeyanToyboxWheelStickTest
add_executable(ArkeyanToyboxWheelStickTest host/toybox/wheel_stick_test.cpp)
target_include_directories(ArkeyanToyboxWheelStickTest PRIVATE .)

# The Toy Box grids' scroll: the least that shows the cursor, a section's header at the top (host/toybox/grid.h): ./ArkeyanToyboxGridTest
add_executable(ArkeyanToyboxGridTest host/toybox/grid_test.cpp host/toybox/grid.cpp)
target_include_directories(ArkeyanToyboxGridTest PRIVATE .)

# Atomic virtual figure and swapper replacements (no device or figure files): ./ArkeyanToyboxSwapTest
add_executable(ArkeyanToyboxSwapTest host/toybox/swap_test.cpp host/portal_prompt.cpp)
target_include_directories(ArkeyanToyboxSwapTest PRIVATE .)

# A trap's Villain row (host/toybox/trap_villain.h): the choices of each element, the write, the evolved switch, in a
# scratch collection (no game data): ./ArkeyanToyboxTrapTest
add_executable(ArkeyanToyboxTrapTest host/toybox/trap_villain_test.cpp host/toybox/trap_villain.cpp)
target_include_directories(ArkeyanToyboxTrapTest PRIVATE .)
target_link_libraries(ArkeyanToyboxTrapTest PRIVATE ArkeyanArtReader)

# The game Add a figure's versions panel names for each version (host/toybox/version_game.h): ./ArkeyanToyboxVersionGameTest
add_executable(ArkeyanToyboxVersionGameTest host/toybox/version_game_test.cpp host/toybox/version_game.cpp)
target_include_directories(ArkeyanToyboxVersionGameTest PRIVATE .)
target_link_libraries(ArkeyanToyboxVersionGameTest PRIVATE ArkeyanArtReader)

# Add a figure for a seat: the toys of its families, then a row that shows every toy (host/toybox/add_list.h): ./ArkeyanToyboxAddListTest
add_executable(ArkeyanToyboxAddListTest host/toybox/add_list_test.cpp host/toybox/add_list.cpp)
target_include_directories(ArkeyanToyboxAddListTest PRIVATE .)
target_link_libraries(ArkeyanToyboxAddListTest PRIVATE ArkeyanArtReader)

# Swap halves: a row's spin through its side's 16 halves, what refuses a half (host/toybox/swap_halves.h): ./ArkeyanToyboxSwapHalvesTest
add_executable(ArkeyanToyboxSwapHalvesTest host/toybox/swap_halves_test.cpp)
target_include_directories(ArkeyanToyboxSwapHalvesTest PRIVATE .)
target_link_libraries(ArkeyanToyboxSwapHalvesTest PRIVATE ArkeyanArtReader)

# The remembered "resolution scale auto" step-down's file line: ./ArkeyanAutoScaleTest
add_executable(ArkeyanAutoScaleTest gpu/auto_scale_test.cpp)
target_include_directories(ArkeyanAutoScaleTest PRIVATE .)

# The write watch (faults on watched guest pages, the stamps, the cool-down): ./ArkeyanWriteWatchTest
add_executable(ArkeyanWriteWatchTest write_watch_test.cpp write_watch.cpp)
target_include_directories(ArkeyanWriteWatchTest PRIVATE .)
target_link_libraries(ArkeyanWriteWatchTest PRIVATE ArkeyanHostFiles)

# A file read that a passing failure does not cut short (common/read_fully.h, issue #26): ./ArkeyanReadFullyTest
add_executable(ArkeyanReadFullyTest ${CMAKE_SOURCE_DIR}/common/read_fully_test.cpp)
target_include_directories(ArkeyanReadFullyTest PRIVATE .)

# Which textures the bindless heaps bind through their own view (cube maps, arrays, swizzles): ./ArkeyanHeapViewTest
add_executable(ArkeyanHeapViewTest gpu/heap_view_test.cpp)
target_include_directories(ArkeyanHeapViewTest PRIVATE .)

# The Metal text of a group of the game's shaders: ./ArkeyanShaderGroupTest
add_executable(ArkeyanShaderGroupTest gpu/shader_group_test.cpp)
target_include_directories(ArkeyanShaderGroupTest PRIVATE .)

# What a Vulkan device lacks for the translated shaders, and the driver's logcat lines: ./ArkeyanVulkanSupportTest
add_executable(ArkeyanVulkanSupportTest gpu/vulkan_support_test.cpp)
target_include_directories(ArkeyanVulkanSupportTest PRIVATE .)

# BC textures decoded for a GPU that has none (gpu/block_textures.h; no GPU, no game data): ./ArkeyanBlockTexturesTest
add_executable(ArkeyanBlockTexturesTest gpu/block_textures_test.cpp ${CMAKE_SOURCE_DIR}/common/host/art/xenos_texture.cpp
    ${CMAKE_SOURCE_DIR}/common/host/art/etc1.cpp)
target_include_directories(ArkeyanBlockTexturesTest PRIVATE . ${CMAKE_SOURCE_DIR}/thirdparty/plume)

# Vulkan: a draw's constants in one upload buffer, inside its descriptor's range: ./ArkeyanConstantOffsetsTest
add_executable(ArkeyanConstantOffsetsTest gpu/constant_offsets_test.cpp)
target_include_directories(ArkeyanConstantOffsetsTest PRIVATE .)

# The float rules of an online session between two systems: no fused a*b+c, FFmpeg's tables with the same bits on
# every computer (docs/runtime/host/netplay.md, "A Mac and a Windows PC"): ./ArkeyanFloatRulesTest
add_executable(ArkeyanFloatRulesTest ${CMAKE_SOURCE_DIR}/tests/float_rules_test.cpp)

# The input each inflate call takes, the same on every computer (#347): ./ArkeyanInflateSplitTest
add_executable(ArkeyanInflateSplitTest netplay/inflate_split_test.cpp)
target_link_libraries(ArkeyanInflateSplitTest PRIVATE ArkeyanMiniz)

# A crash report reaches the copy of the log too, the one the launcher keeps: ./ArkeyanLogTest
add_executable(ArkeyanLogTest host/log_test.cpp host/log.cpp host/settings.cpp host/window_size.cpp host/pad_map.cpp
    host/toybox/pad_bindings.cpp host/mouse.cpp host/stb_impl.cpp)
target_include_directories(ArkeyanLogTest PRIVATE .)
target_include_directories(ArkeyanLogTest SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/stb)
target_compile_definitions(ArkeyanLogTest PRIVATE ARKEYAN_VERSION="${PROJECT_VERSION}")
target_link_libraries(ArkeyanLogTest PRIVATE ArkeyanRecompGpu ArkeyanHostFiles fmt::fmt SDL3::SDL3-static)
arkeyan_add_tests(ArkeyanLogTest)

# The clear log and the summary of a report, on made-up logs: ./ArkeyanLogTextTest
add_executable(ArkeyanLogTextTest ${CMAKE_SOURCE_DIR}/common/host/log_text_test.cpp ${CMAKE_SOURCE_DIR}/common/host/log_text.cpp ${CMAKE_SOURCE_DIR}/common/host/log_verdict.cpp)
target_include_directories(ArkeyanLogTextTest PRIVATE .)
arkeyan_add_tests(ArkeyanLogTextTest)

# What a report says first, one made-up log per rule: ./ArkeyanLogVerdictTest
add_executable(ArkeyanLogVerdictTest host/log_verdict_test.cpp ${CMAKE_SOURCE_DIR}/common/host/log_text.cpp ${CMAKE_SOURCE_DIR}/common/host/log_verdict.cpp)
target_include_directories(ArkeyanLogVerdictTest PRIVATE .)
arkeyan_add_tests(ArkeyanLogVerdictTest)
# The same for a log a player sent: ArkeyanReadLog <file>...
add_executable(ArkeyanReadLog ${CMAKE_SOURCE_DIR}/tools/read_log.cpp ${CMAKE_SOURCE_DIR}/common/host/log_text.cpp ${CMAKE_SOURCE_DIR}/common/host/log_verdict.cpp)
target_include_directories(ArkeyanReadLog PRIVATE .)

# The perf log's clock counts nanoseconds: ./ArkeyanClockTest
add_executable(ArkeyanClockTest platform/clock_test.cpp)
target_include_directories(ArkeyanClockTest PRIVATE .)

add_executable(ArkeyanJmpBufTest platform/jmpbuf_test.cpp platform/jmpbuf.cpp)
target_include_directories(ArkeyanJmpBufTest PRIVATE .)
arkeyan_add_tests(ArkeyanJmpBufTest)

# Read-backs kept by request, for online play's depth write-back: ./ArkeyanReadbackQueueTest
add_executable(ArkeyanReadbackQueueTest gpu/readback_queue_test.cpp)
target_include_directories(ArkeyanReadbackQueueTest PRIVATE .)
arkeyan_add_tests(ArkeyanReadbackQueueTest)

# A fault report names the recompiled function it stopped in (dladdr finds sub_XXXXXXXX): ./ArkeyanCrashSymbolsTest
if(NOT WIN32)
    add_executable(ArkeyanCrashSymbolsTest platform/crash_symbols_test.cpp)
    target_include_directories(ArkeyanCrashSymbolsTest PRIVATE .)
    arkeyan_crash_names(ArkeyanCrashSymbolsTest)
endif()

# The buffer cache's range hash (chunks shared by overlapping ranges): ./ArkeyanRangeHashTest
add_executable(ArkeyanRangeHashTest gpu/range_hash_test.cpp)
target_include_directories(ArkeyanRangeHashTest PRIVATE . ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp/thirdparty/xxHash)

# Guest indices in host order, 16-bit and 32-bit: ./ArkeyanIndexConvertTest
add_executable(ArkeyanIndexConvertTest gpu/index_convert_test.cpp)
target_include_directories(ArkeyanIndexConvertTest PRIVATE .)

# The frame's wait for pipelines built in the background: ./ArkeyanPipelineWaitTest
add_executable(ArkeyanPipelineWaitTest gpu/pipeline_wait_test.cpp)
target_include_directories(ArkeyanPipelineWaitTest PRIVATE .)

# The guest heap's range checks, on a heap of its own; no game code: ./ArkeyanGuestHeapTest
add_executable(ArkeyanGuestHeapTest guest_heap_test.cpp memory.cpp)
target_include_directories(ArkeyanGuestHeapTest PRIVATE .)
target_include_directories(ArkeyanGuestHeapTest SYSTEM PRIVATE ${ARKEYAN_XENON_UTILS})
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_options(ArkeyanGuestHeapTest PRIVATE "SHELL:-iquote ${ARKEYAN_XENON_UTILS}")
endif()

# The guard pages around guest memory: an access past guest address 0xFFFFFFFF faults (#628): ./ArkeyanMemoryGuardTest
add_executable(ArkeyanMemoryGuardTest memory_guard_test.cpp memory.cpp)
target_include_directories(ArkeyanMemoryGuardTest PRIVATE .)
target_include_directories(ArkeyanMemoryGuardTest SYSTEM PRIVATE ${ARKEYAN_XENON_UTILS})
target_link_libraries(ArkeyanMemoryGuardTest PRIVATE ArkeyanHostFiles)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_options(ArkeyanMemoryGuardTest PRIVATE "SHELL:-iquote ${ARKEYAN_XENON_UTILS}")
endif()

# GuestHeap against a reference model: seeded allocs and frees, a full heap, several threads: ./ArkeyanGuestHeapModelTest
add_executable(ArkeyanGuestHeapModelTest guest_heap_model_test.cpp memory.cpp)
target_include_directories(ArkeyanGuestHeapModelTest PRIVATE .)
target_include_directories(ArkeyanGuestHeapModelTest SYSTEM PRIVATE ${ARKEYAN_XENON_UTILS})
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_options(ArkeyanGuestHeapModelTest PRIVATE "SHELL:-iquote ${ARKEYAN_XENON_UTILS}")
endif()

# When the stall report fires (a game swapping on without drawing), with a fake clock: ./ArkeyanStallWatchTest
add_executable(ArkeyanStallWatchTest d3d/stall_watch_test.cpp)
target_include_directories(ArkeyanStallWatchTest PRIVATE .)

# The Toy Box script's portal items, place= and remove= (host/portal_script.h; no game data): ./ArkeyanPortalScriptTest
add_executable(ArkeyanPortalScriptTest host/portal_script_test.cpp)
target_include_directories(ArkeyanPortalScriptTest PRIVATE .)

# The models that show a button over a glyph texture (host/glyphs.h, Model: the letters skipped, the texture matrix): ./ArkeyanGlyphModelsTest
add_executable(ArkeyanGlyphModelsTest host/glyph_models_test.cpp host/glyph_models.cpp host/glyph_assets.cpp
    ${CMAKE_SOURCE_DIR}/common/host/art/alchemy_archive.cpp ${CMAKE_SOURCE_DIR}/common/host/art/cafe_texture.cpp ${CMAKE_SOURCE_DIR}/common/host/art/etc1.cpp ${CMAKE_SOURCE_DIR}/common/host/art/lux_images.cpp
    ${CMAKE_SOURCE_DIR}/common/host/art/xenos_texture.cpp ${CMAKE_SOURCE_DIR}/common/wiiu/surface/layout.cpp ${CMAKE_SOURCE_DIR}/common/wiiu/surface/tiling.cpp)
target_include_directories(ArkeyanGlyphModelsTest PRIVATE .)
target_include_directories(ArkeyanGlyphModelsTest PRIVATE ${CMAKE_SOURCE_DIR}/engines/alchemy)
target_include_directories(ArkeyanGlyphModelsTest SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp/thirdparty/xxHash)
target_link_libraries(ArkeyanGlyphModelsTest PRIVATE ArkeyanGlyphDraw)

# The players' profiles (host/profiles.h): the environment, the names the fonts draw, the gamer picture tile (a PNG made
# in memory; no game data): ./ArkeyanProfilesTest
add_executable(ArkeyanProfilesTest host/profiles_test.cpp host/profiles.cpp host/stb_impl.cpp)
target_include_directories(ArkeyanProfilesTest PRIVATE .)
target_include_directories(ArkeyanProfilesTest SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/stb)

# The controllers as the title reads them (host/input.h; no SDL, no game data): ./ArkeyanInputTest
add_executable(ArkeyanInputTest host/input_test.cpp host/input.cpp)
target_include_directories(ArkeyanInputTest PRIVATE .)
target_link_libraries(ArkeyanInputTest PRIVATE ArkeyanNetplay) # ARKEYAN_PRESS counts guest time in a deterministic run

# The on-screen touch buttons (host/touch.h; no SDL, no game data): ./ArkeyanTouchTest
add_executable(ArkeyanTouchTest host/touch_test.cpp host/touch.cpp host/pad_map.cpp)
target_include_directories(ArkeyanTouchTest PRIVATE .)

# The mouse's names, bindings and capture (host/mouse.h; no SDL, no game data): ./ArkeyanMouseTest
add_executable(ArkeyanMouseTest host/mouse_test.cpp host/mouse.cpp)
target_include_directories(ArkeyanMouseTest PRIVATE .)

# The game window's size (host/window_size.h; no SDL, no game data): ./ArkeyanWindowSizeTest
add_executable(ArkeyanWindowSizeTest host/window_size_test.cpp host/window_size.cpp)
target_include_directories(ArkeyanWindowSizeTest PRIVATE .)
# Where a console's two screens go, and the second one's window (no SDL, no game data): ./ArkeyanSecondScreenTest
add_executable(ArkeyanSecondScreenTest host/second_screen_test.cpp)
target_include_directories(ArkeyanSecondScreenTest PRIVATE .)

# Settings parser test (launcher.ini, environment, command line; no game data needed): ./ArkeyanSettingsTest
add_executable(ArkeyanSettingsTest host/settings_test.cpp ${CMAKE_SOURCE_DIR}/common/host/log_text.cpp ${CMAKE_SOURCE_DIR}/common/host/log_verdict.cpp host/settings.cpp host/window_size.cpp host/pad_map.cpp host/toybox/pad_bindings.cpp host/mouse.cpp)
target_include_directories(ArkeyanSettingsTest PRIVATE .)
target_link_libraries(ArkeyanSettingsTest PRIVATE fmt::fmt SDL3::SDL3-static)
# The runtime's start without a game: the log's first lines, the window, the GPU's output in it (./ArkeyanDisplayCheck
# [seconds], not a ctest: it opens a window). On Android the runtime-only build, libdisplaycheck.so of the check app
# (tools/android/runtime_test.sh).
set(ARKEYAN_DISPLAY_CHECK_SOURCES host/display_check.cpp host/display.cpp host/log.cpp host/settings.cpp
    host/window_size.cpp host/pad_map.cpp host/toybox/pad_bindings.cpp host/mouse.cpp write_watch.cpp)
if(ANDROID)
    add_library(ArkeyanDisplayCheck SHARED ${ARKEYAN_DISPLAY_CHECK_SOURCES})
    set_target_properties(ArkeyanDisplayCheck PROPERTIES OUTPUT_NAME displaycheck)
else()
    add_executable(ArkeyanDisplayCheck EXCLUDE_FROM_ALL ${ARKEYAN_DISPLAY_CHECK_SOURCES})
endif()
target_include_directories(ArkeyanDisplayCheck PRIVATE .)
target_compile_definitions(ArkeyanDisplayCheck PRIVATE ARKEYAN_VERSION="${PROJECT_VERSION}")
target_link_libraries(ArkeyanDisplayCheck PRIVATE ArkeyanRecompGpu ArkeyanHostFiles ArkeyanNetplay fmt::fmt
    SDL3::SDL3-static)
# The game's options both hosts apply (host/game_options.cpp): FPS cap, languages, Nightmare. ./ArkeyanGameOptionsTest
add_executable(ArkeyanGameOptionsTest host/game_options_test.cpp host/game_options.cpp)
target_include_directories(ArkeyanGameOptionsTest PRIVATE .)
target_link_libraries(ArkeyanGameOptionsTest PRIVATE fmt::fmt SDL3::SDL3-static)

# Fonts are data, not game content: Outfit and Bungee (SIL Open Font License, licence files next to them). On macOS
# they live in the app bundle's Resources/fonts (SDL_GetBasePath returns that directory); elsewhere they are copied
# next to the executable.
set(ARKEYAN_FONT_FILES
    ${CMAKE_SOURCE_DIR}/resources/launcher/fonts/Outfit-Variable.ttf
    ${CMAKE_SOURCE_DIR}/resources/launcher/fonts/Bungee-Regular.ttf
    ${CMAKE_SOURCE_DIR}/resources/launcher/fonts/OFL-Outfit.txt
    ${CMAKE_SOURCE_DIR}/resources/launcher/fonts/OFL-Bungee.txt)
if(NOT ARKEYAN_UWP)
    if(APPLE)
        set_source_files_properties(${ARKEYAN_FONT_FILES} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/fonts)
        target_sources(ArkeyanRuntime PRIVATE ${ARKEYAN_FONT_FILES})
    else()
        add_custom_command(TARGET ArkeyanRuntime POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/resources/launcher/fonts $<TARGET_FILE_DIR:ArkeyanRuntime>/fonts)
    endif()
endif()

if(APPLE)
    # Double-clickable game bundle, ad-hoc signed. A sibling link points to its executable
    # so command-line runs keep working.
    set(ARKEYAN_MACOS_MINIMUM ${CMAKE_OSX_DEPLOYMENT_TARGET})
    if(NOT ARKEYAN_MACOS_MINIMUM)
        # Without a deployment target the compiler targets the build machine's macOS major release.
        execute_process(COMMAND sw_vers -productVersion OUTPUT_VARIABLE ARKEYAN_MACOS_MINIMUM OUTPUT_STRIP_TRAILING_WHITESPACE)
        string(REGEX REPLACE "^([0-9]+).*" "\\1.0" ARKEYAN_MACOS_MINIMUM "${ARKEYAN_MACOS_MINIMUM}")
    endif()

    set(ARKEYAN_ICON ${CMAKE_SOURCE_DIR}/resources/macos/ArkeyanRuntime.icns)
    if(EXISTS "${ARKEYAN_GAME_ICON_DIR}/game_icon.icns" AND NOT ARKEYAN_KIT_BUILD)
        set(ARKEYAN_ICON "${ARKEYAN_GAME_ICON_DIR}/game_icon.icns")
    endif()
    target_sources(ArkeyanRuntime PRIVATE ${ARKEYAN_ICON})
    set_source_files_properties(${ARKEYAN_ICON} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    # Ship the third-party notices in the bundle; listing it as a bundle resource keeps them in sync with the target.
    target_sources(ArkeyanRuntime PRIVATE ${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.md)
    set_source_files_properties(${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.md PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    get_filename_component(ARKEYAN_ICON_FILE "${ARKEYAN_ICON}" NAME)
    # macOS keys the Dock's icon on the identifier and the bundle version: a player's game carries its own version (an update
    # gets its icon again), and a local build (no kit) another identifier, so a test build's neutral icon never stands in
    # for the player's game.
    set(ARKEYAN_BUNDLE_ID_SUFFIX "")
    if(NOT ARKEYAN_KIT_BUILD)
        set(ARKEYAN_BUNDLE_ID_SUFFIX ".dev")
    endif()
    set_target_properties(ArkeyanRuntime PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_SOURCE_DIR}/resources/macos/Info.plist.in
        MACOSX_BUNDLE_BUNDLE_NAME "${ARKEYAN_RUNTIME_NAME}"
        MACOSX_BUNDLE_GUI_IDENTIFIER org.ssarecomp.${ARKEYAN_BUNDLE_ID}${ARKEYAN_BUNDLE_ID_SUFFIX}
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${ARKEYAN_GAME_VERSION}
        MACOSX_BUNDLE_BUNDLE_VERSION ${ARKEYAN_GAME_VERSION}
        MACOSX_BUNDLE_ICON_FILE "${ARKEYAN_ICON_FILE}")
    target_link_libraries(ArkeyanRuntime PRIVATE "-framework CoreGraphics" "-framework IOKit" "-framework CoreFoundation")
    target_sources(ArkeyanRuntime PRIVATE host/portal_usb_mac.cpp) # Xbox portals through IOKit (no libusb on a Mac)
    add_custom_command(TARGET ArkeyanRuntime POST_BUILD
        COMMAND codesign --force --sign - --timestamp=none $<TARGET_BUNDLE_DIR:ArkeyanRuntime>
        COMMAND ${CMAKE_COMMAND} -E rm -f "${CMAKE_CURRENT_BINARY_DIR}/${ARKEYAN_RUNTIME_NAME}"
        COMMAND ${CMAKE_COMMAND} -E create_symlink "${ARKEYAN_RUNTIME_NAME}.app/Contents/MacOS/${ARKEYAN_RUNTIME_NAME}" "${CMAKE_CURRENT_BINARY_DIR}/${ARKEYAN_RUNTIME_NAME}"
        VERBATIM)
endif()

# Remove only this game's old output after a successful rebuild; the target and identifier stay stable.
if(NOT ARKEYAN_RUNTIME_NAME STREQUAL ARKEYAN_BUNDLE_ID)
    if(APPLE)
        add_custom_command(TARGET ArkeyanRuntime POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E rm -rf "${CMAKE_CURRENT_BINARY_DIR}/${ARKEYAN_BUNDLE_ID}.app"
            COMMAND ${CMAKE_COMMAND} -E rm -f "${CMAKE_CURRENT_BINARY_DIR}/${ARKEYAN_BUNDLE_ID}"
            VERBATIM)
    else()
        add_custom_command(TARGET ArkeyanRuntime POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E rm -f "${CMAKE_CURRENT_BINARY_DIR}/${ARKEYAN_BUNDLE_ID}${CMAKE_EXECUTABLE_SUFFIX}"
            VERBATIM)
    endif()
endif()

add_executable(ArkeyanRenderScaleTest d3d/render_scale_test.cpp)

# A texture pack replacement's mip range and the debug tint: ./ArkeyanPackSamplingTest
add_executable(ArkeyanPackSamplingTest d3d/pack_sampling_test.cpp)
target_include_directories(ArkeyanPackSamplingTest PRIVATE .)

# Frame generation's rules: when a frame is made, the pacing (gpu/fsr/framegen_rules.h): ./ArkeyanFrameGenTest
add_executable(ArkeyanFrameGenTest gpu/fsr/framegen_test.cpp)
target_include_directories(ArkeyanFrameGenTest PRIVATE .)

# What a failed swap chain acquire or present leads to (gpu/swapchain_recovery.h): ./ArkeyanSwapChainRecoveryTest
add_executable(ArkeyanSwapChainRecoveryTest gpu/swapchain_recovery_test.cpp)
target_include_directories(ArkeyanSwapChainRecoveryTest PRIVATE .)

# Desktop Windows' graphics API: the choice and the fallback (gpu/gpu_backend.h): ./ArkeyanGpuBackendTest
add_executable(ArkeyanGpuBackendTest gpu/gpu_backend_test.cpp)
target_include_directories(ArkeyanGpuBackendTest PRIVATE .)

# What a game says when no graphics API starts (gpu/no_gpu.h): ./ArkeyanNoGpuTest
add_executable(ArkeyanNoGpuTest gpu/no_gpu_test.cpp)
target_include_directories(ArkeyanNoGpuTest PRIVATE .)

# The vsync mode for a refresh rate and the display cadence: ./ArkeyanPresentModeTest
add_executable(ArkeyanPresentModeTest gpu/present_mode_test.cpp)
target_include_directories(ArkeyanPresentModeTest PRIVATE .)

# Where the present pass draws the frame, letterboxed or filled: ./ArkeyanPresentRectTest
add_executable(ArkeyanPresentRectTest gpu/present_rect_test.cpp)
target_include_directories(ArkeyanPresentRectTest PRIVATE .)

# The automatic 60 -> 30 policy on recorded and made-up frame sequences: ./ArkeyanFrameRateFallbackTest
add_executable(ArkeyanFrameRateFallbackTest host/settings_fallback_test.cpp)
target_include_directories(ArkeyanFrameRateFallbackTest PRIVATE .)
# Direct3D 12's first frames: when none reaches the screen, Vulkan (gpu/first_frame.h): ./ArkeyanFirstFrameTest
add_executable(ArkeyanFirstFrameTest gpu/first_frame_test.cpp)
target_include_directories(ArkeyanFirstFrameTest PRIVATE .)
# SDL video selection and Linux native driver retries, without SDL or game data: ./ArkeyanVideoDriverTest
add_executable(ArkeyanVideoDriverTest host/video_driver_test.cpp)
target_include_directories(ArkeyanVideoDriverTest PRIVATE .)
# The SDL hints set at startup (Steam's on-screen keyboard off, the portals ignored by the gamepad code): ./ArkeyanSdlHintsTest
add_executable(ArkeyanSdlHintsTest host/sdl_hints_test.cpp host/sdl_hints.cpp)
target_include_directories(ArkeyanSdlHintsTest PRIVATE .)
target_link_libraries(ArkeyanSdlHintsTest PRIVATE SDL3::SDL3-static)

# When a guest's spin loop gives its processor away: ./ArkeyanSpinWaitTest
add_executable(ArkeyanSpinWaitTest platform/spin_wait_test.cpp)
target_include_directories(ArkeyanSpinWaitTest PRIVATE .)

# The portal speaker's ADPCM decoder against a test-only encoder (no game data needed): ./ArkeyanPortalAdpcmTest
add_executable(ArkeyanPortalAdpcmTest host/portal_adpcm.cpp host/portal_adpcm_test.cpp)
target_include_directories(ArkeyanPortalAdpcmTest PRIVATE .)

# The macOS HID portal's control SET_REPORT and SDL's macOS device path (no device needed): ./ArkeyanPortalHidReportTest
add_executable(ArkeyanPortalHidReportTest host/portal_hid_report_test.cpp)
target_include_directories(ArkeyanPortalHidReportTest PRIVATE .)

# The USB (Xbox) portals' descriptor parsing, Xbox 360 framing, error names and udev rule; on macOS also the IOKit
# transport's device list (no device needed, nothing opened): ./ArkeyanPortalUsbTest
add_executable(ArkeyanPortalUsbTest host/portal_usb_test.cpp)
target_include_directories(ArkeyanPortalUsbTest PRIVATE .)
if(APPLE)
    target_sources(ArkeyanPortalUsbTest PRIVATE host/portal_usb_mac.cpp)
    target_link_libraries(ArkeyanPortalUsbTest PRIVATE "-framework IOKit" "-framework CoreFoundation")
endif()

# The USB backend over a fake Xbox 360 portal (no device needed): ./ArkeyanPortalUsbBackendTest
add_executable(ArkeyanPortalUsbBackendTest host/portal_usb.cpp host/portal_usb_backend_test.cpp)
target_include_directories(ArkeyanPortalUsbBackendTest PRIVATE .)
target_link_libraries(ArkeyanPortalUsbBackendTest PRIVATE SDL3::SDL3-static)
if(APPLE)
    target_sources(ArkeyanPortalUsbBackendTest PRIVATE host/portal_usb_mac.cpp)
    target_link_libraries(ArkeyanPortalUsbBackendTest PRIVATE "-framework IOKit" "-framework CoreFoundation")
elseif(WIN32 AND NOT ARKEYAN_UWP)
    target_sources(ArkeyanPortalUsbBackendTest PRIVATE host/portal_usb_win.cpp host/portal_gip_win.cpp host/windows_devices.cpp)
    target_compile_definitions(ArkeyanPortalUsbBackendTest PRIVATE _WIN32_WINNT=0x0A00)
    target_link_libraries(ArkeyanPortalUsbBackendTest PRIVATE cfgmgr32 setupapi winusb runtimeobject ole32)
endif()

# The Traptanium speaker's route per portal model and the computer's stream, on the game's framing (no game data needed): ./ArkeyanPortalSpeakerTest
add_executable(ArkeyanPortalSpeakerTest host/portal_speaker.cpp host/portal_adpcm.cpp host/portal_identity.cpp ${CMAKE_SOURCE_DIR}/common/host/figures/figure_data.cpp host/portal_speaker_test.cpp)
target_include_directories(ArkeyanPortalSpeakerTest PRIVATE .)

# The output device: the default unless it is a portal's, on fake device names (no audio device): ./ArkeyanAudioDeviceTest
add_executable(ArkeyanAudioDeviceTest host/audio_device_test.cpp)
target_include_directories(ArkeyanAudioDeviceTest PRIVATE .)

# The speakers setting: its words, the auto rule, the 5.1 channel order, the stereo fold unchanged (no game data, no audio device): ./ArkeyanSpeakersTest
add_executable(ArkeyanSpeakersTest host/speakers_test.cpp)
target_include_directories(ArkeyanSpeakersTest PRIVATE .)

# The online audio reserve: silence first on an empty device queue, a frame dropped past the cap, the playback speed; the [perf] render times (no audio device): ./ArkeyanAudioReserveTest
add_executable(ArkeyanAudioReserveTest host/audio_reserve_test.cpp)
target_include_directories(ArkeyanAudioReserveTest PRIVATE .)

# The Toy Box link: its messages and the game's end on the loopback, with a fake window (no game data needed): ./ArkeyanToyboxLinkTest
add_executable(ArkeyanToyboxLinkTest host/toybox_link_test.cpp ${CMAKE_SOURCE_DIR}/common/host/toybox_link.cpp host/toybox_remote.cpp ${CMAKE_SOURCE_DIR}/common/host/toybox_socket.cpp
    host/collection/presence.cpp)
target_include_directories(ArkeyanToyboxLinkTest PRIVATE .)
target_link_libraries(ArkeyanToyboxLinkTest PRIVATE ArkeyanArtReader)
if(WIN32)
    target_link_libraries(ArkeyanToyboxLinkTest PRIVATE ws2_32)
endif()

# The online room's link: its messages and the game's end on the loopback, with a small launcher of the test, and when the rows
# of the F3 > Online page show (no game data needed): ./ArkeyanRoomLinkTest
add_executable(ArkeyanRoomLinkTest host/room_link_test.cpp host/room_link.cpp host/room_client.cpp ${CMAKE_SOURCE_DIR}/common/host/toybox_link.cpp
    ${CMAKE_SOURCE_DIR}/common/host/toybox_socket.cpp)
target_include_directories(ArkeyanRoomLinkTest PRIVATE .)
target_link_libraries(ArkeyanRoomLinkTest PRIVATE ArkeyanArtReader)
if(WIN32)
    target_link_libraries(ArkeyanRoomLinkTest PRIVATE ws2_32)
endif()

# RecompLauncher's channel (host/recomp_achievements.h): unlocks, saves loaded, Casual, a connection lost, against a small
# launcher of the test (a pipe or a socket path, and 127.0.0.1): ./ArkeyanRecompAchievementsTest
add_executable(ArkeyanRecompAchievementsTest host/recomp_achievements_test.cpp host/recomp_achievements.cpp
    ${CMAKE_SOURCE_DIR}/common/host/toybox_socket.cpp)
target_include_directories(ArkeyanRecompAchievementsTest PRIVATE .)
target_link_libraries(ArkeyanRecompAchievementsTest PRIVATE ArkeyanArtReader)
if(WIN32)
    target_link_libraries(ArkeyanRecompAchievementsTest PRIVATE ws2_32)
endif()
arkeyan_add_tests(ArkeyanRecompAchievementsTest)

# A real portal's toys read and written while no game runs, against the emulated portal (no game data needed): ./ArkeyanPortalToysTest
add_executable(ArkeyanPortalToysTest host/portal_toys.cpp host/portal_toys_test.cpp host/portal_emulated.cpp host/portal_identity.cpp ${CMAKE_SOURCE_DIR}/common/host/figures/figure_data.cpp)
target_include_directories(ArkeyanPortalToysTest PRIVATE .)
target_link_libraries(ArkeyanPortalToysTest PRIVATE SDL3::SDL3-static)

# A real portal's toys in an online session, against two emulated portals (no game data needed): ./ArkeyanOnlineToysTest
add_executable(ArkeyanOnlineToysTest host/portal_online_toys.cpp host/portal_online_toys_test.cpp host/portal_toys.cpp host/portal_emulated.cpp host/portal_identity.cpp)
target_include_directories(ArkeyanOnlineToysTest PRIVATE .)
target_link_libraries(ArkeyanOnlineToysTest PRIVATE ArkeyanArtReader)
arkeyan_add_tests(ArkeyanOnlineToysTest)

# The portals of a host without online play (host/local_portal.h): every real one, and the emulated one.
add_library(ArkeyanLocalPortal STATIC host/portal_session.cpp host/portal_emulated.cpp host/portal_identity.cpp
    host/portal_speaker.cpp
    host/portal_traffic.cpp host/portal_hid.cpp host/portal_adpcm.cpp host/portal_async.cpp host/portal_usb.cpp
    host/portal_mixed.cpp host/portal_copies.cpp host/windows_devices.cpp ${CMAKE_SOURCE_DIR}/common/host/figures/figure_data.cpp
    host/portal_toys.cpp host/portal_probe_main.cpp)
target_include_directories(ArkeyanLocalPortal PRIVATE .)
target_link_libraries(ArkeyanLocalPortal PUBLIC ArkeyanHostFiles PRIVATE SDL3::SDL3-static)
if(APPLE)
    target_sources(ArkeyanLocalPortal PRIVATE host/portal_usb_mac.cpp)
    target_link_libraries(ArkeyanLocalPortal PRIVATE "-framework IOKit" "-framework CoreFoundation")
elseif(WIN32 AND NOT ARKEYAN_UWP)
    target_sources(ArkeyanLocalPortal PRIVATE host/portal_usb_win.cpp host/portal_gip_win.cpp)
    target_compile_definitions(ArkeyanLocalPortal PRIVATE _WIN32_WINNT=0x0A00)
    target_link_libraries(ArkeyanLocalPortal PRIVATE cfgmgr32 setupapi winusb runtimeobject ole32)
endif()
arkeyan_quality(ArkeyanLocalPortal)

# The devices of the Wii U and the 3DS hosts, with the Toy Box and the F3 menu (host/console_input.h).
add_library(ArkeyanConsoleInput STATIC host/console_input.cpp host/console_menu.cpp host/input.cpp host/mouse_input.cpp
    host/player_devices.cpp host/active_device.cpp host/report.cpp host/gamemenu_debug.cpp host/machine_state.cpp
    host/perf_log.cpp host/second_screen.cpp)
target_include_directories(ArkeyanConsoleInput PUBLIC .)
# The game's id is the program's (ARKEYAN_GAME_ID): each program compiles host/local_portal.cpp, the portal's functions.
# The Toy Box, then its defaults for what these hosts do not have (online play, movies, a game without an adapter).
target_link_libraries(ArkeyanConsoleInput PUBLIC ArkeyanWiiGlyphs ArkeyanToybox ArkeyanToyboxHost ArkeyanLocalPortal
    ArkeyanHostFiles SDL3::SDL3-static)
arkeyan_quality(ArkeyanConsoleInput)

# arkeyan-portal: --portal-toys alone, shipped with the launcher so a real portal's toys need no game installed
add_executable(ArkeyanPortalTool host/portal_tool.cpp host/portal_toys_main.cpp host/portal_toys.cpp host/portal_async.cpp
    host/portal_hid.cpp host/portal_adpcm.cpp host/portal_mixed.cpp host/portal_emulated.cpp host/portal_identity.cpp
    ${CMAKE_SOURCE_DIR}/common/host/toybox_link.cpp ${CMAKE_SOURCE_DIR}/common/host/figures/figure_data.cpp)
set_target_properties(ArkeyanPortalTool PROPERTIES OUTPUT_NAME arkeyan-portal)
target_include_directories(ArkeyanPortalTool PRIVATE . host)
target_link_libraries(ArkeyanPortalTool PRIVATE SDL3::SDL3-static)
if(APPLE)
    target_sources(ArkeyanPortalTool PRIVATE host/portal_usb.cpp host/portal_usb_mac.cpp)
    target_link_libraries(ArkeyanPortalTool PRIVATE "-framework IOKit" "-framework CoreFoundation")
elseif(WIN32 AND NOT ARKEYAN_UWP)
    target_sources(ArkeyanPortalTool PRIVATE host/portal_usb.cpp host/portal_usb_win.cpp host/portal_gip_win.cpp host/windows_devices.cpp)
    target_compile_definitions(ArkeyanPortalTool PRIVATE _WIN32_WINNT=0x0A00)
    target_link_libraries(ArkeyanPortalTool PRIVATE cfgmgr32 setupapi winusb runtimeobject ole32)
else()
    target_sources(ArkeyanPortalTool PRIVATE host/portal_usb.cpp)
endif()

# Real portal I/O off the title's threads, with a fake device that stalls (no game data needed): ./ArkeyanPortalAsyncTest
add_executable(ArkeyanPortalAsyncTest host/portal_async.cpp host/portal_async_test.cpp)
target_include_directories(ArkeyanPortalAsyncTest PRIVATE .)
target_link_libraries(ArkeyanPortalAsyncTest PRIVATE SDL3::SDL3-static)
if(WIN32)
    target_link_libraries(ArkeyanPortalAsyncTest PRIVATE winmm) # timeBeginPeriod
endif()

# Figure library test (no game data needed): ./ArkeyanFigureTest [--iso <disc image>] [<figure dump>...]
add_executable(ArkeyanFigureTest host/figures/figure_test.cpp host/portal_emulated.cpp host/portal_identity.cpp d3d/xenos.cpp)
target_include_directories(ArkeyanFigureTest PRIVATE .)
target_link_libraries(ArkeyanFigureTest PRIVATE ArkeyanHostFiles plume ArkeyanXenonUtils fmt::fmt SDL3::SDL3-static)

# A Unity game's data (Cloud Patrol's pictures and theme) on synthetic files; with CLOUDPATROL_OBB, the game's own:
# ./ArkeyanUnityAssetsTest
add_executable(ArkeyanUnityAssetsTest ${CMAKE_SOURCE_DIR}/common/host/art/unity_assets_test.cpp)
target_include_directories(ArkeyanUnityAssetsTest PRIVATE .)
target_link_libraries(ArkeyanUnityAssetsTest PRIVATE ArkeyanArtReader)

# Disc pictures: the texture, archive and image readers on synthetic data (no game data needed); with SSA_ISO and/or
# GIANTS_ISO set, each game's pictures read from its disc into a scratch ARKEYAN_DATA: ./ArkeyanArtTest
add_executable(ArkeyanArtTest host/art/art_test.cpp host/stb_impl.cpp)
target_include_directories(ArkeyanArtTest PRIVATE .)
target_include_directories(ArkeyanArtTest SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/stb)
target_link_libraries(ArkeyanArtTest PRIVATE ArkeyanHostFiles)
if(NOT ARKEYAN_UWP)
    target_sources(ArkeyanArtTest PRIVATE ${CMAKE_SOURCE_DIR}/tests/accents_test.cpp host/launcher.cpp host/launcher_games.cpp host/xex_title.cpp
        host/portal_emulated.cpp host/texture_pack.cpp host/dds.cpp host/log.cpp host/settings.cpp host/window_size.cpp host/pad_map.cpp host/toybox/pad_bindings.cpp host/mouse.cpp host/portable.cpp
        ${CMAKE_SOURCE_DIR}/tools/arkeyan-builder/process.cpp ${ARKEYAN_GAME_DIR}/info.cpp)
    target_compile_definitions(ArkeyanArtTest PRIVATE ARKEYAN_VERSION="test" ARKEYAN_ACCENTS_TEST)
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        # Keep existing launcher/log warnings visible without hiding path-test failures.
        target_compile_options(ArkeyanArtTest PRIVATE -Wno-error=unused-const-variable -Wno-error=missing-field-initializers)
    endif()
    target_include_directories(ArkeyanArtTest PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp/thirdparty/xxHash)
    target_include_directories(ArkeyanArtTest SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/stb)
    target_link_libraries(ArkeyanArtTest PRIVATE ArkeyanXenonUtils fmt::fmt SDL3::SDL3-static)
    if(WIN32)
        target_sources(ArkeyanArtTest PRIVATE platform/win32/SSARecomp.rc)
    endif()
endif()

# Collection library test (no game data, never the player's folders: a scratch collection): ./ArkeyanCollectionTest
add_executable(ArkeyanCollectionTest host/collection/collection_test.cpp)
target_include_directories(ArkeyanCollectionTest PRIVATE .)
target_link_libraries(ArkeyanCollectionTest PRIVATE ArkeyanArtReader)

# The picture lookups' memory of the portraits folders (synthetic pictures in a scratch folder): ./ArkeyanPictureLookupTest
add_executable(ArkeyanPictureLookupTest ${CMAKE_SOURCE_DIR}/common/host/collection/picture_lookup_test.cpp)
target_include_directories(ArkeyanPictureLookupTest PRIVATE .)
target_link_libraries(ArkeyanPictureLookupTest PRIVATE ArkeyanArtReader)

# The shared collection's figures and notice (host/shared_collection.h; no game data): ./ArkeyanSharedCollectionTest
add_executable(ArkeyanSharedCollectionTest host/shared_collection_test.cpp)
target_include_directories(ArkeyanSharedCollectionTest PRIVATE .)
target_link_libraries(ArkeyanSharedCollectionTest PRIVATE ArkeyanArtReader)

# Data folder helper and its migration (no game data, scratch folders only): ./ArkeyanDatadirTest
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Windows")
    add_executable(ArkeyanDatadirTest ${CMAKE_SOURCE_DIR}/common/host/collection/datadir_test.cpp)
    target_include_directories(ArkeyanDatadirTest PRIVATE .)
    target_link_libraries(ArkeyanDatadirTest PRIVATE ArkeyanArtReader)
endif()

# "Copy the game data" and the folder reader (synthetic files, scratch folders only): ./ArkeyanGameDataTest <scratch dir>
add_executable(ArkeyanGameDataTest host/collection/game_data_test.cpp)
target_include_directories(ArkeyanGameDataTest PRIVATE .)
target_link_libraries(ArkeyanGameDataTest PRIVATE ArkeyanHostFiles)

# The file list of the kit and of an installed game, and its checker (synthetic files, scratch folders only): ./ArkeyanFileListTest <scratch dir>
add_executable(ArkeyanFileListTest ${CMAKE_SOURCE_DIR}/common/host/collection/file_list_test.cpp ${CMAKE_SOURCE_DIR}/common/host/collection/file_list.cpp)
target_include_directories(ArkeyanFileListTest PRIVATE .)
target_link_libraries(ArkeyanFileListTest PRIVATE ArkeyanArtReader)

# The disc reader on damaged and crafted images (synthetic files, scratch folders only): ./ArkeyanVfsTest <scratch dir>
add_executable(ArkeyanVfsTest vfs_test.cpp)
target_include_directories(ArkeyanVfsTest PRIVATE .)
target_link_libraries(ArkeyanVfsTest PRIVATE ArkeyanHostFiles)
# A Wii U game's folders and .wua archives, with and without its update (invented titles, scratch folders only): ./ArkeyanWiiuTitleTest <scratch dir>
add_executable(ArkeyanWiiuTitleTest disc/wiiu_title_test.cpp)
target_include_directories(ArkeyanWiiuTitleTest PRIVATE .)
target_link_libraries(ArkeyanWiiuTitleTest PRIVATE ArkeyanHostFiles libzstd_static)
arkeyan_quality(ArkeyanWiiuTitleTest)
add_test(NAME ArkeyanWiiuTitleTest COMMAND ArkeyanWiiuTitleTest ${CMAKE_CURRENT_BINARY_DIR}/wiiu-title-test)

# The Wii disc reader on synthetic RVZ images, damaged and crafted ones too: ./ArkeyanRvzTest [scratch dir]; with
# --disc <image.rvz>, a real disc's files are listed and its hashes checked.
# The button glyphs of the consoles' games (runtime/host/atlas_glyphs.h): drawn with the embedded Bungee and stb_truetype.
add_library(ArkeyanWiiGlyphs STATIC host/atlas_glyphs.cpp)
target_include_directories(ArkeyanWiiGlyphs PUBLIC .)
target_link_libraries(ArkeyanWiiGlyphs PUBLIC ArkeyanGlyphDraw)
target_include_directories(ArkeyanWiiGlyphs SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/stb
    ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp/thirdparty/xxHash)
target_link_libraries(ArkeyanWiiGlyphs PRIVATE SDL3::SDL3-static)
arkeyan_quality(ArkeyanWiiGlyphs)
add_executable(ArkeyanWiiGlyphsTest host/atlas_glyphs_test.cpp)
target_link_libraries(ArkeyanWiiGlyphsTest PRIVATE ArkeyanWiiGlyphs SDL3::Headers)
arkeyan_add_tests(ArkeyanWiiGlyphsTest)
# The looks of our button pictures (host/glyph_draw.h): ./ArkeyanGlyphDrawTest
add_executable(ArkeyanGlyphDrawTest host/glyph_draw_test.cpp)
target_link_libraries(ArkeyanGlyphDrawTest PRIVATE ArkeyanWiiGlyphs)
arkeyan_quality(ArkeyanGlyphDrawTest)
arkeyan_add_tests(ArkeyanGlyphDrawTest)
# What the consoles, the engine and the games add to this folder's targets and tests (ARKEYAN_PARTS, the top
# CMakeLists.txt).
foreach(part IN LISTS ARKEYAN_PARTS)
    include(${part})
endforeach()

add_executable(ArkeyanRvzTest disc/rvz_test.cpp)
target_include_directories(ArkeyanRvzTest PRIVATE .)
target_link_libraries(ArkeyanRvzTest PRIVATE ArkeyanHostFiles)

# The 3DS reader on synthetic NCCH, NCSD and CIA files, encrypted and damaged ones too: ./ArkeyanCtrTest [scratch dir];
# with --disc <file> [--code <out>] [--exheader <out>], what a real decrypted dump holds.
add_executable(ArkeyanCtrTest ${CMAKE_SOURCE_DIR}/common/disc/ctr_test.cpp)
target_include_directories(ArkeyanCtrTest PRIVATE .)
target_link_libraries(ArkeyanCtrTest PRIVATE ArkeyanHostFiles)

# The portable game's pack and the game's reader of it (synthetic files, scratch folders only): ./ArkeyanPortablePackTest <scratch dir>
add_executable(ArkeyanPortablePackTest host/collection/portable_pack_test.cpp)
target_include_directories(ArkeyanPortablePackTest PRIVATE .)
target_link_libraries(ArkeyanPortablePackTest PRIVATE ArkeyanHostFiles)

# Chests added from the launcher: its request and status files (synthetic kinds, a scratch folder).
add_executable(ArkeyanChestsTest host/collection/chests_test.cpp host/collection/chests.cpp)
target_include_directories(ArkeyanChestsTest PRIVATE .)
target_link_libraries(ArkeyanChestsTest PRIVATE ArkeyanArtReader)

# The launcher's presence snapshot and the worker with the link disabled (synthetic states only).
add_executable(ArkeyanPresenceTest game.cpp host/collection/presence_test.cpp host/collection/presence.cpp
    host/toybox_remote.cpp ${CMAKE_SOURCE_DIR}/common/host/toybox_socket.cpp ${CMAKE_SOURCE_DIR}/common/host/toybox_link.cpp host/dds.cpp host/texture_pack.cpp)
target_include_directories(ArkeyanPresenceTest PRIVATE . ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp/thirdparty/xxHash)
target_link_libraries(ArkeyanPresenceTest PRIVATE ArkeyanArtReader)
if(WIN32)
    target_link_libraries(ArkeyanPresenceTest PRIVATE ws2_32)
endif()

# Save backups, atomic writes, restoring and the running game's marker (no game data, scratch folders only): ./ArkeyanSavesTest
add_executable(ArkeyanSavesTest host/collection/save_backup_test.cpp)
target_include_directories(ArkeyanSavesTest PRIVATE .)
target_link_libraries(ArkeyanSavesTest PRIVATE ArkeyanArtReader)

# Achievements (the XDBF reader), unlocks and play time (synthetic data, scratch folders; the discs given are only read):
# ./ArkeyanProgressTest [<disc>.iso...].
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Windows")
    add_executable(ArkeyanProgressTest host/collection/progress_test.cpp ${CMAKE_SOURCE_DIR}/common/host/collection/achievements.cpp)
    target_include_directories(ArkeyanProgressTest PRIVATE .)
    target_link_libraries(ArkeyanProgressTest PRIVATE ArkeyanHostFiles ArkeyanXenonUtils fmt::fmt SDL3::SDL3-static)
endif()

if(ARKEYAN_UWP)
    set_target_properties(ArkeyanPortalTest ArkeyanPortalAdpcmTest ArkeyanPortalSpeakerTest ArkeyanSpeakersTest ArkeyanFigureTest ArkeyanArtTest ArkeyanCollectionTest ArkeyanSettingsTest ArkeyanUwpSettingsTest ArkeyanGameOptionsTest ArkeyanCommandsTest ArkeyanDebugScreenTest ArkeyanRecompGpuTest PROPERTIES EXCLUDE_FROM_ALL ON)
endif()

add_library(ArkeyanNetplayTransport STATIC netplay/chacha20.cpp netplay/protocol.cpp netplay/session.cpp netplay/socket.cpp
    host/secure_random.cpp)
target_include_directories(ArkeyanNetplayTransport PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ArkeyanNetplayTransport PUBLIC ArkeyanNetplay)
if(WIN32)
    target_link_libraries(ArkeyanNetplayTransport PUBLIC ws2_32 bcrypt) # bcrypt: host/secure_random.cpp
endif()
arkeyan_quality(ArkeyanNetplayTransport)
add_executable(ArkeyanNetplayProtocolTest netplay/protocol_test.cpp)
add_executable(ArkeyanNetplaySessionTest netplay/session_test.cpp)
target_link_libraries(ArkeyanNetplayProtocolTest PRIVATE ArkeyanNetplayTransport)
target_link_libraries(ArkeyanNetplaySessionTest PRIVATE ArkeyanNetplayTransport)
if(WIN32)
    target_link_libraries(ArkeyanNetplaySessionTest PRIVATE winmm) # timeBeginPeriod
    target_compile_definitions(ArkeyanNetplaySessionTest PRIVATE _WIN32_WINNT=0x0A00) # SetProcessInformation
endif()
add_executable(ArkeyanSecureRandomTest host/secure_random_test.cpp)
target_link_libraries(ArkeyanSecureRandomTest PRIVATE ArkeyanNetplayTransport)
arkeyan_add_tests(ArkeyanNetplayProtocolTest ArkeyanNetplaySessionTest ArkeyanSecureRandomTest)
# Its sessions play in real time over simulated links (long round trips, a slow uplink, loss bursts).
set_tests_properties(ArkeyanNetplaySessionTest PROPERTIES TIMEOUT 240)

add_executable(ArkeyanNetplaySetupTest netplay/session_setup_test.cpp host/game_options.cpp host/settings.cpp host/window_size.cpp
    host/pad_map.cpp host/toybox/pad_bindings.cpp host/mouse.cpp host/profiles.cpp host/stb_impl.cpp)
target_include_directories(ArkeyanNetplaySetupTest PRIVATE .)
target_include_directories(ArkeyanNetplaySetupTest SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/stb)
target_link_libraries(ArkeyanNetplaySetupTest PRIVATE ArkeyanNetplayTransport fmt::fmt SDL3::SDL3-static)
arkeyan_add_tests(ArkeyanNetplaySetupTest)
set_tests_properties(ArkeyanNetplaySetupTest PROPERTIES WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

add_executable(ArkeyanNetplayStartupTest netplay/session_startup_test.cpp)
target_link_libraries(ArkeyanNetplayStartupTest PRIVATE ArkeyanNetplay)
arkeyan_add_tests(ArkeyanNetplayStartupTest)
set_tests_properties(ArkeyanNetplayStartupTest PROPERTIES
    ENVIRONMENT "ARKEYAN_NETPLAY_HOST=1234;ARKEYAN_NETPLAY_DETERMINISTIC=0;ARKEYAN_NETPLAY_DELIVERY=frame;ARKEYAN_NETPLAY_SCHEDULE=cooperative")
