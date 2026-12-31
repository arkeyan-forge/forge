# Our changes to submodules are kept as patches in patches/; each is applied to a fresh checkout. Included by
# CMakeLists.txt, and run alone (cmake -P cmake/patches.cmake) by tools/make_kit.sh prepare, before the kits' parallel
# configures, which would otherwise apply them at the same time.
get_filename_component(ARKEYAN_PATCH_ROOT ${CMAKE_CURRENT_LIST_DIR} DIRECTORY)

function(arkeyan_apply_patch directory patch)
    execute_process(COMMAND git apply --reverse --check ${patch}
        WORKING_DIRECTORY ${directory} RESULT_VARIABLE already_applied OUTPUT_QUIET ERROR_QUIET)
    if(NOT already_applied EQUAL 0)
        execute_process(COMMAND git apply ${patch} WORKING_DIRECTORY ${directory} RESULT_VARIABLE result)
        if(NOT result EQUAL 0)
            message(FATAL_ERROR "Could not apply ${patch} to ${directory}")
        endif()
    endif()
endfunction()

# Patches that change the lines around each other's: applied in order unless the last one already is (the first's
# reverse check fails once a later one changed its context).
function(arkeyan_apply_patch_chain directory)
    list(GET ARGN -1 last)
    execute_process(COMMAND git apply --reverse --check ${last}
        WORKING_DIRECTORY ${directory} RESULT_VARIABLE already_applied OUTPUT_QUIET ERROR_QUIET)
    if(NOT already_applied EQUAL 0)
        foreach(patch IN LISTS ARGN)
            arkeyan_apply_patch(${directory} ${patch})
        endforeach()
    endif()
endfunction()

# XenonRecomp: missing instructions, fixes; then the Wii's write-gather pipe, its stores the host's (write_gather_pipe);
# then the floating point operations, which give the console's default NaN on every host; then fctid, which rounds a
# half to even on every host; then vexptefp and vlogefp, which give the same bits on every host; then the Wii U's code
# (missing instructions, its compiler's switches, small files).
arkeyan_apply_patch_chain(${ARKEYAN_PATCH_ROOT}/thirdparty/XenonRecomp ${ARKEYAN_PATCH_ROOT}/patches/xenonrecomp.patch
    ${ARKEYAN_PATCH_ROOT}/patches/xenonrecomp_gather_pipe.patch ${ARKEYAN_PATCH_ROOT}/patches/xenonrecomp_nan_sign.patch
    ${ARKEYAN_PATCH_ROOT}/patches/xenonrecomp_fctid.patch ${ARKEYAN_PATCH_ROOT}/patches/xenonrecomp_exp2_log2.patch
    ${ARKEYAN_PATCH_ROOT}/patches/xenonrecomp_espresso.patch)
# XenosRecomp: Skylanders shader conventions; shaders it cannot translate are skipped instead of aborting.
arkeyan_apply_patch(${ARKEYAN_PATCH_ROOT}/thirdparty/XenosRecomp ${ARKEYAN_PATCH_ROOT}/patches/xenosrecomp.patch)
# plume, in order:
# - plume: MinGW headers, UWP CoreWindow swapchains, pipelines Metal rejects reported as null.
# - plume_queue_order: Metal command buffers of a queue run in order, as on D3D12 and Vulkan.
# - plume_vulkan_strict: R8G8B8A8_USCALED vertex format (Vulkan rejects an integer attribute read as float), and a
#   Vulkan pipeline the driver rejects is returned as null like Metal's and D3D12's.
# - plume_metal_compression: Metal render and depth targets without shader-write usage, which keeps their lossless
#   compression on Apple GPUs (docs/runtime/gpu/plume_backends.md).
# - plume_swapchain_result: the swap chain's last acquire or present result (Vulkan: the VkResult), so the runtime can
#   name a failure and rebuild the swap chain (docs/runtime/gpu/plume_backends.md).
# - plume_d3d12_blend: D3D12 pipelines give each render target its own blend and write mask (IndependentBlendEnable),
#   as Metal and Vulkan do.
# - plume_present_latest: vsync that shows the newest frame at each refresh without waiting for the display (Vulkan
#   MAILBOX, D3D12 sync interval 0 without tearing), and the frames the display has shown (D3D12 frame statistics, Metal
#   presented handlers), for refresh rates that are not a multiple of the frame rate (gpu/present_mode.h); and, with
#   vsync on, a minimum time each frame stays on the display (Metal presentAfterMinimumDuration), so a 60 FPS game on a
#   120 Hz display shows every frame for two refreshes.
# - plume_metal_errors: the error of a Metal command buffer that failed, one line per kind.
# - plume_metal_library: a Metal shader from a library the runtime compiled for a group of shaders (gpu/metal_shaders.h).
# - plume_refused: a buffer or a texture the driver refuses is null on every backend, a swap chain that could not be
#   made or resized is left empty for the runtime to make again, and no wait for a Vulkan submission that failed.
set(ARKEYAN_PLUME_PATCHES plume plume_queue_order plume_vulkan_strict plume_metal_compression plume_swapchain_result
    plume_d3d12_blend plume_present_latest plume_metal_errors plume_metal_library plume_refused)
list(TRANSFORM ARKEYAN_PLUME_PATCHES REPLACE "(.+)" "${ARKEYAN_PATCH_ROOT}/patches/\\1.patch")
arkeyan_apply_patch_chain(${ARKEYAN_PATCH_ROOT}/thirdparty/plume ${ARKEYAN_PLUME_PATCHES})
