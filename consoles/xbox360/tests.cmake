# The Xbox 360's tests, included by runtime/CMakeLists.txt: a name without a folder is the runtime's.
# The depth write-back's tile-by-tile offsets against xenos::Tiled2D: ./ArkeyanTiledDepthTest
add_executable(ArkeyanTiledDepthTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/tiled_depth_test.cpp d3d/xenos.cpp)
target_include_directories(ArkeyanTiledDepthTest PRIVATE .)
target_link_libraries(ArkeyanTiledDepthTest PRIVATE plume ArkeyanXenonUtils SDL3::SDL3-static)

# The colour write-back's packing (a resolve the CPU reads, put in guest memory as the 360 stores it): ./ArkeyanResolveWritebackTest
add_executable(ArkeyanResolveWritebackTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/resolve_writeback_test.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/resolve_writeback.cpp d3d/xenos.cpp)
target_include_directories(ArkeyanResolveWritebackTest PRIVATE .)
target_link_libraries(ArkeyanResolveWritebackTest PRIVATE plume ArkeyanXenonUtils SDL3::SDL3-static)

# A read-only resource lock's cached-window address mapped to the allocation's window: ./ArkeyanResourceLockTest
add_executable(ArkeyanResourceLockTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/resource_lock_test.cpp)
target_include_directories(ArkeyanResourceLockTest PRIVATE .)

# 16-bit vertex component pairs back in order after the 32-bit swap: ./ArkeyanVertexPairsTest
add_executable(ArkeyanVertexPairsTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/vertex_pairs_test.cpp)
target_include_directories(ArkeyanVertexPairsTest PRIVATE .)

# Where a HUD draw goes in the wide frame (a corner piece to the window's corner): ./ArkeyanFrameAnchorTest
add_executable(ArkeyanFrameAnchorTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/frame_anchor_test.cpp)
target_include_directories(ArkeyanFrameAnchorTest PRIVATE .)

# Render target slots of one draw that share an EDRAM key but not a surface: ./ArkeyanMrtAliasTest
add_executable(ArkeyanMrtAliasTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/mrt_alias_test.cpp)
target_include_directories(ArkeyanMrtAliasTest PRIVATE .)

# The write masks of the render targets a pixel shader does not write: ./ArkeyanTargetWritesTest
add_executable(ArkeyanTargetWritesTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/target_writes_test.cpp)
target_include_directories(ArkeyanTargetWritesTest PRIVATE .)

# The texture fetch constants a pixel shader's microcode reads: ./ArkeyanShaderSamplersTest
add_executable(ArkeyanShaderSamplersTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/shader_samplers_test.cpp)
target_include_directories(ArkeyanShaderSamplersTest PRIVATE .)

# The frame dump's float scan (NaN, infinities, negatives, denormals): ./ArkeyanFloatScanTest
add_executable(ArkeyanFloatScanTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/float_scan_test.cpp)
target_include_directories(ArkeyanFloatScanTest PRIVATE .)

# Empty and malformed movie frames must be black and terminal: ./ArkeyanBinkFrameTest
add_executable(ArkeyanBinkFrameTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/bink_frame_test.cpp)
target_include_directories(ArkeyanBinkFrameTest PRIVATE .)

# The actual Bink hooks with synthetic guest calls, no game code or GPU: ./ArkeyanBinkDisplayTest
add_executable(ArkeyanBinkDisplayTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/bink_display_test.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/bink_display.cpp memory.cpp)
target_include_directories(ArkeyanBinkDisplayTest PRIVATE ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/tests/include .)
target_include_directories(ArkeyanBinkDisplayTest SYSTEM PRIVATE
    ${ARKEYAN_XENON_UTILS} ${ARKEYAN_XENON_THIRDPARTY}/simde)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_options(ArkeyanBinkDisplayTest PRIVATE "SHELL:-iquote ${ARKEYAN_XENON_UTILS}")
endif()

# The layout record (#72): parsed envelopes, the checks, table entries and ranges equal to the constant path, thunk slots
# in gaps, the lookup cost both ways. Invented layouts, no game code: ./ArkeyanGuestLayoutTest
add_executable(ArkeyanGuestLayoutTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/guest_layout_test.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/guest_layout.cpp)
target_include_directories(ArkeyanGuestLayoutTest PRIVATE .)
target_include_directories(ArkeyanGuestLayoutTest SYSTEM PRIVATE ${ARKEYAN_XENON_UTILS} ${ARKEYAN_XENON_THIRDPARTY}/simde)

# Where host thunks go in the code's padding: ./ArkeyanThunkSlotTest
add_executable(ArkeyanThunkSlotTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/thunk_slot_test.cpp)
target_include_directories(ArkeyanThunkSlotTest PRIVATE .)

# When a guest yield backs off, and the scope that keeps a working job from it, with a fake clock: ./ArkeyanYieldBackOffTest
add_executable(ArkeyanYieldBackOffTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/yield_backoff_test.cpp)
target_include_directories(ArkeyanYieldBackOffTest PRIVATE .)

# A timed wait sleeps until its deadline, without polling its last millisecond: ./ArkeyanTimedWaitTest
add_executable(ArkeyanTimedWaitTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/timed_wait_test.cpp)
target_include_directories(ArkeyanTimedWaitTest PRIVATE .)

# A replaced save package set aside until the game closes it, in a scratch folder: ./ArkeyanContentAsideTest
add_executable(ArkeyanContentAsideTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/content_aside_test.cpp)
target_include_directories(ArkeyanContentAsideTest PRIVATE .)

# What MmQueryAddressProtect answers for physical memory (its cache attributes): ./ArkeyanAddressProtectTest
add_executable(ArkeyanAddressProtectTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/address_protect_test.cpp)
target_include_directories(ArkeyanAddressProtectTest PRIVATE .)

# What NtFreeVirtualMemory answers for each call (its status): ./ArkeyanFreeVirtualTest
add_executable(ArkeyanFreeVirtualTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/free_virtual_test.cpp)
target_include_directories(ArkeyanFreeVirtualTest PRIVATE .)

# What NtQueryVirtualMemory answers for reserved, committed and decommitted pages: ./ArkeyanPageStatesTest
add_executable(ArkeyanPageStatesTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/page_states_test.cpp)
target_include_directories(ArkeyanPageStatesTest PRIVATE .)

# The frame rate limiter's schedule and wait, with a fake clock: ./ArkeyanFrameLimiterTest
add_executable(ArkeyanFrameLimiterTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/frame_limiter_test.cpp)
target_include_directories(ArkeyanFrameLimiterTest PRIVATE .)

# ARKEYAN_LEVEL's file redirect, the first level or ARKEYAN_LEVEL_FROM's (consoles/xbox360/kernel/level_redirect.h; no game data): ./ArkeyanLevelRedirectTest
add_executable(ArkeyanLevelRedirectTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/level_redirect_test.cpp)
target_include_directories(ArkeyanLevelRedirectTest PRIVATE .)

# System notifications and the sign-in UI (consoles/xbox360/kernel/xam_notify.h; no game data): ./ArkeyanXamNotifyTest
add_executable(ArkeyanXamNotifyTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/xam_notify_test.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/xam_notify.cpp)
target_include_directories(ArkeyanXamNotifyTest PRIVATE .)

# The console's settings file (consoles/xbox360/host/uwp/settings_file.cpp): defaults, the game's own section. ./ArkeyanUwpSettingsTest
add_executable(ArkeyanUwpSettingsTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/uwp/settings_file_test.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/host/uwp/settings_file.cpp host/settings.cpp host/window_size.cpp host/pad_map.cpp host/toybox/pad_bindings.cpp host/mouse.cpp)
target_include_directories(ArkeyanUwpSettingsTest PRIVATE .)
target_link_libraries(ArkeyanUwpSettingsTest PRIVATE fmt::fmt SDL3::SDL3-static)

# The wide scene and frame sizes for a window's shape: ./ArkeyanUltrawideTest
add_executable(ArkeyanUltrawideTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/ultrawide_test.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/ultrawide.cpp)
target_include_directories(ArkeyanUltrawideTest PRIVATE . ${ARKEYAN_GAME_DIR})

# Upscaling: the jitter sequence, the camera vote (d3d/upscale_math.h), the settings and scales (gpu/upscale_mode.h),
# the SPIR-V reflection of FSR's backend (gpu/fsr/spirv_reflect.h): ./ArkeyanUpscaleTest
add_executable(ArkeyanUpscaleTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/upscale_test.cpp gpu/fsr/spirv_reflect.cpp)
target_include_directories(ArkeyanUpscaleTest PRIVATE .)

# Which draws stand at a place, for a texture drawn repainted there: ./ArkeyanPlaceSwapTest
add_executable(ArkeyanPlaceSwapTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/place_swap_test.cpp)
target_include_directories(ArkeyanPlaceSwapTest PRIVATE .)

# The pacer of per-frame simulation steps, with a fake clock: ./ArkeyanStepPacerTest
add_executable(ArkeyanStepPacerTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/step_pacer_test.cpp)
target_include_directories(ArkeyanStepPacerTest PRIVATE .)

# The ring scan's register file: a run of writes as the same writes one at a time: ./ArkeyanRingRegistersTest
add_executable(ArkeyanRingRegistersTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/ring_registers_test.cpp)
target_include_directories(ArkeyanRingRegistersTest PRIVATE .)

# Where the PM4 ring scan reads from across command buffer detours (issue #39): ./ArkeyanRingCursorTest
add_executable(ArkeyanRingCursorTest ${CMAKE_SOURCE_DIR}/consoles/xbox360/d3d/ring_cursor_test.cpp)
target_include_directories(ArkeyanRingCursorTest PRIVATE .)

# The achievement calls of a title on a fake guest context, against a disc: ./ArkeyanAchievementsKernelTest <disc>.iso
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Windows")
    add_executable(ArkeyanAchievementsKernelTest EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/xam_achievements_test.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/xam_achievements.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/objects.cpp host/pause.cpp
        host/recomp_achievements.cpp ${CMAKE_SOURCE_DIR}/common/host/toybox_socket.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/overlapped.cpp memory.cpp ${CMAKE_SOURCE_DIR}/common/host/collection/achievements.cpp)
    target_include_directories(ArkeyanAchievementsKernelTest PRIVATE .)
    target_include_directories(ArkeyanAchievementsKernelTest SYSTEM PRIVATE ${ARKEYAN_PPC_DIR} ${ARKEYAN_XENON_UTILS}) # as ArkeyanRuntime's
    arkeyan_tidy_standin(ArkeyanAchievementsKernelTest)
    target_link_libraries(ArkeyanAchievementsKernelTest PRIVATE ArkeyanHostFiles ArkeyanXenonUtils fmt::fmt SDL3::SDL3-static)

    # Host calls into the guest, thread memory over 2000 create/exit cycles, the dispatcher table; the game's code range,
    # no game code: ./ArkeyanGuestThreadTest
    add_executable(ArkeyanGuestThreadTest EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/consoles/xbox360/thread_test.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/thread.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/indirect_call_guard.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/kernel/objects.cpp host/pause.cpp
        memory.cpp ${ARKEYAN_PLATFORM_SOURCES})
    target_include_directories(ArkeyanGuestThreadTest PRIVATE .)
    target_include_directories(ArkeyanGuestThreadTest SYSTEM PRIVATE ${ARKEYAN_PPC_DIR} ${ARKEYAN_XENON_UTILS}) # as ArkeyanRuntime's
    arkeyan_tidy_standin(ArkeyanGuestThreadTest)
    target_link_libraries(ArkeyanGuestThreadTest PRIVATE ArkeyanXenonUtils)
    arkeyan_layout_record(ArkeyanGuestThreadTest)
endif()
