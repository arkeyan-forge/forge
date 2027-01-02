# The 3DS host (docs/runtime/3ds/): a 3DS game's program, translated by ArkeyanArmRecomp --3ds, on the host's kernel.
set(HOST ${CMAKE_SOURCE_DIR}/runtime/host)

# The GPU: its command lists, its vertex programs, its triangles on the CPU (the reference) for a renderer to take over.
add_library(ArkeyanCtrPica STATIC pica/gpu.cpp pica/formats.cpp pica/shader.cpp pica/raster.cpp)
target_include_directories(ArkeyanCtrPica PUBLIC ${CMAKE_SOURCE_DIR}/runtime)
arkeyan_quality(ArkeyanCtrPica)
add_executable(ArkeyanPicaTest pica/pica_test.cpp)
target_link_libraries(ArkeyanPicaTest PRIVATE ArkeyanCtrPica)
arkeyan_quality(ArkeyanPicaTest)
arkeyan_add_tests(ArkeyanPicaTest)

# The kernel and the services, on the Xbox 360 host's sound output.
add_library(ArkeyanCtrHost STATIC kernel.cpp services.cpp apt.cpp dsp.cpp dsp_mixer.cpp fs.cpp gsp.cpp hid.cpp ir.cpp
    save_data.cpp system.cpp y2r.cpp ${HOST}/audio.cpp ${HOST}/pause.cpp ${HOST}/portal_adpcm.cpp
    ${HOST}/portal_identity.cpp ${HOST}/portal_speaker.cpp ${HOST}/windows_devices.cpp)
target_include_directories(ArkeyanCtrHost PUBLIC ${CMAKE_SOURCE_DIR}/runtime)
target_include_directories(ArkeyanCtrHost SYSTEM PUBLIC ${CMAKE_SOURCE_DIR}/tools/recompilers/armrecomp)
target_compile_options(ArkeyanCtrHost PUBLIC -fno-strict-aliasing)
target_link_libraries(ArkeyanCtrHost PUBLIC ArkeyanHostFiles PRIVATE SDL3::SDL3-static)
if(WIN32)
    target_link_libraries(ArkeyanCtrHost PRIVATE cfgmgr32)
endif()
arkeyan_quality(ArkeyanCtrHost)
# Made-up programs' calls and requests, a save in a scratch folder: ./ArkeyanCtrKernelTest
add_executable(ArkeyanCtrKernelTest kernel_test.cpp ${CMAKE_SOURCE_DIR}/runtime/gpu/frame_stats.cpp)
target_link_libraries(ArkeyanCtrKernelTest PRIVATE ArkeyanCtrHost SDL3::SDL3-static)
arkeyan_quality(ArkeyanCtrKernelTest)
arkeyan_add_tests(ArkeyanCtrKernelTest)
add_executable(ArkeyanCtrDspTest dsp_mixer_test.cpp)
target_link_libraries(ArkeyanCtrDspTest PRIVATE ArkeyanCtrHost)
arkeyan_quality(ArkeyanCtrDspTest)
arkeyan_add_tests(ArkeyanCtrDspTest)

# The screens and the pictures on the host's GPU.
add_library(ArkeyanCtrDisplay STATIC display.cpp pica/host_renderer.cpp ${HOST}/display.cpp ${HOST}/dds.cpp
    ${HOST}/texture_pack.cpp)
target_include_directories(ArkeyanCtrDisplay SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp/thirdparty/xxHash)
target_link_libraries(ArkeyanCtrDisplay PUBLIC ArkeyanCtrPica ArkeyanCtrHost ArkeyanConsoleInput ArkeyanRecompGpu)
arkeyan_quality(ArkeyanCtrDisplay)
# Where the screens go and what the pad presses: ./ArkeyanCtrScreensTest
add_executable(ArkeyanCtrScreensTest screens_test.cpp)
target_include_directories(ArkeyanCtrScreensTest PRIVATE ${CMAKE_SOURCE_DIR}/runtime)
arkeyan_quality(ArkeyanCtrScreensTest)
arkeyan_add_tests(ArkeyanCtrScreensTest)

# A game's program, from its translation (private/3ds/<id>/arm): the only targets that need a game. The top
# CMakeLists.txt lists them.
function(arkeyan_3ds_game target id)
    string(TOUPPER ARKEYAN_${id}_ARM_DIR dir)
    set(${dir} "" CACHE PATH "ArkeyanArmRecomp --3ds output of ${id}")
    if(NOT ${dir})
        return()
    endif()
    file(GLOB translated CONFIGURE_DEPENDS ${${dir}}/arm_recomp.*.cpp)
    add_library(${target}Code STATIC ${translated} ${${dir}}/arm_func_mapping.cpp)
    arkeyan_translated_code(${target}Code)
    target_include_directories(${target}Code PRIVATE ${${dir}} ${CMAKE_SOURCE_DIR}/tools/recompilers/armrecomp)
    target_compile_options(${target}Code PRIVATE -ffp-contract=off -fno-strict-aliasing -w)
    arkeyan_game_dir(game ${id})
    file(GLOB sources CONFIGURE_DEPENDS ${game}/*.cpp)
    add_executable(${target} ${CMAKE_SOURCE_DIR}/consoles/3ds/main.cpp ${sources}
        ${CMAKE_SOURCE_DIR}/runtime/host/console_level.cpp ${CMAKE_SOURCE_DIR}/runtime/host/local_portal.cpp
        ${CMAKE_SOURCE_DIR}/runtime/host/log.cpp ${CMAKE_SOURCE_DIR}/runtime/write_watch.cpp)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${game}/game.txt)
    file(STRINGS ${game}/game.txt name REGEX "^name=")
    file(STRINGS ${game}/game.txt version REGEX "^version=")
    string(REPLACE "name=" "" name "${name}")
    string(REPLACE "version=" "" version "${version}")
    target_compile_definitions(${target} PRIVATE ARKEYAN_GAME_ID="${id}" ARKEYAN_VERSION="${PROJECT_VERSION}"
        ARKEYAN_GAME_VERSION="${version}" "ARKEYAN_WINDOW_TITLE=\"${name} ${version}\"")
    target_link_libraries(${target} PRIVATE ${target}Code ArkeyanCtrDisplay)
    if(WIN32) # UTF-8 paths: without it a folder with an accent or Cyrillic in its name is not found
        target_sources(${target} PRIVATE ${CMAKE_SOURCE_DIR}/runtime/platform/win32/SSARecomp.rc)
    endif()
    arkeyan_quality(${target})
    arkeyan_crash_names(${target})
    if(ARKEYAN_KIT_BUILD)
        arkeyan_installed_name(${target} ${id})
        if(APPLE)
            set(ARKEYAN_MACOS_MINIMUM ${ARKEYAN_MACOS_MINIMUM} PARENT_SCOPE)
        endif()
        # The one game of this build: the pipeline lists go in its data folder.
        get_target_property(inputs ArkeyanGameInputs COMPILE_DEFINITIONS)
        list(FILTER inputs EXCLUDE REGEX "^ARKEYAN_GAME_ID=")
        set_target_properties(ArkeyanGameInputs PROPERTIES COMPILE_DEFINITIONS "${inputs};ARKEYAN_GAME_ID=\"${id}\"")
    endif()
endfunction()
