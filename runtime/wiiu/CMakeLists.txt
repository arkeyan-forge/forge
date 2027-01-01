# The Wii U host (docs/runtime/wiiu/): one library a folder, each with its own list of sources and tests.
set(ARKEYAN_WIIU_PPC_DIR "" CACHE PATH "XenonRecomp output of a Wii U game (private/<game>/ppc): builds ArkeyanWiiuRuntime")
set(ARKEYAN_WIIU_GAME superchargers_wiiu CACHE STRING "Which one, its folder in games/: imaginators_wiiu, ssa_wiiu, superchargers_wiiu, swapforce_wiiu or trapteam_wiiu")

add_library(ArkeyanWiiuGuest INTERFACE)
target_include_directories(ArkeyanWiiuGuest INTERFACE ${CMAKE_SOURCE_DIR}/runtime)
if(ARKEYAN_WIIU_PPC_DIR)
    target_include_directories(ArkeyanWiiuGuest SYSTEM BEFORE INTERFACE ${ARKEYAN_WIIU_PPC_DIR})
else()
    target_include_directories(ArkeyanWiiuGuest SYSTEM BEFORE INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/stub)
endif()
target_include_directories(ArkeyanWiiuGuest SYSTEM INTERFACE ${CMAKE_SOURCE_DIR}/thirdparty/XenonRecomp/thirdparty/simde
    ${CMAKE_SOURCE_DIR}/thirdparty/XenonRecomp/XenonUtils)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR ANDROID)
    # XenonUtils' byteswap.h before the C library's header with the same name (runtime/CMakeLists.txt), alone: its folder
    # has another ppc_context.h.
    configure_file(${ARKEYAN_XENON_UTILS}/byteswap.h ${CMAKE_CURRENT_BINARY_DIR}/include/byteswap.h COPYONLY)
    target_compile_options(ArkeyanWiiuGuest INTERFACE "SHELL:-iquote ${CMAKE_CURRENT_BINARY_DIR}/include")
endif()

foreach(area loader coreinit system surface latte gx2 snd input)
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/${area}/CMakeLists.txt)
        add_subdirectory(${area})
    endif()
endforeach()

# The program of a Wii U game, from its translation (ArkeyanRpxLink's and XenonRecomp's output): the only target that needs
# the game. The host's libraries above do not depend on it: its ppc_config.h is the same for every executable.
if(ARKEYAN_WIIU_PPC_DIR)
    set(ARKEYAN_WIIU_GAME_DIR ${CMAKE_SOURCE_DIR}/games/${ARKEYAN_WIIU_GAME})
    # The pipeline lists are kept in this game's data folder, not in ARKEYAN_GAME's.
    get_target_property(wiiu_inputs ArkeyanGameInputs COMPILE_DEFINITIONS)
    list(FILTER wiiu_inputs EXCLUDE REGEX "^ARKEYAN_GAME_ID=")
    set_target_properties(ArkeyanGameInputs PROPERTIES
        COMPILE_DEFINITIONS "${wiiu_inputs};ARKEYAN_GAME_ID=\"${ARKEYAN_WIIU_GAME}\"")
    file(GLOB ARKEYAN_WIIU_PPC_SOURCES CONFIGURE_DEPENDS ${ARKEYAN_WIIU_PPC_DIR}/ppc_recomp.*.cpp)
    add_library(ArkeyanWiiuRecompLib STATIC ${ARKEYAN_WIIU_PPC_SOURCES} ${ARKEYAN_WIIU_PPC_DIR}/ppc_func_mapping.cpp
        ${ARKEYAN_WIIU_PPC_DIR}/ppc_wiiu_glue.cpp)
    target_include_directories(ArkeyanWiiuRecompLib SYSTEM PUBLIC ${ARKEYAN_WIIU_PPC_DIR}
        ${CMAKE_SOURCE_DIR}/thirdparty/XenonRecomp/thirdparty/simde)
    target_compile_options(ArkeyanWiiuRecompLib PRIVATE -fno-strict-aliasing -Wno-unused-label -Wno-unused-variable
        -include ${CMAKE_CURRENT_SOURCE_DIR}/loader/translated.h)

    file(GLOB ARKEYAN_WIIU_GAME_SOURCES CONFIGURE_DEPENDS ${ARKEYAN_WIIU_GAME_DIR}/*.cpp
        ${CMAKE_SOURCE_DIR}/engines/alchemy/wiiu/*.cpp)
    # SuperChargers' engine, which Imaginators kept.
    if(EXISTS ${ARKEYAN_WIIU_GAME_DIR}/nova_game.h)
        file(GLOB nova_sources CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/engines/alchemy/wiiu/nova/*.cpp)
        list(APPEND ARKEYAN_WIIU_GAME_SOURCES ${nova_sources})
    endif()
    list(FILTER ARKEYAN_WIIU_GAME_SOURCES EXCLUDE REGEX "_test\\.cpp$")
    add_executable(ArkeyanWiiuRuntime main.cpp loader/glue.cpp ${ARKEYAN_WIIU_GAME_SOURCES}
        ${CMAKE_SOURCE_DIR}/runtime/memory.cpp ${CMAKE_SOURCE_DIR}/runtime/write_watch.cpp
        ${CMAKE_SOURCE_DIR}/runtime/host/display.cpp ${CMAKE_SOURCE_DIR}/runtime/host/log.cpp
        ${CMAKE_SOURCE_DIR}/runtime/host/shader_wait.cpp
        ${CMAKE_SOURCE_DIR}/runtime/host/console_level.cpp
        ${CMAKE_SOURCE_DIR}/runtime/host/collection/achievements.cpp ${CMAKE_SOURCE_DIR}/runtime/host/collection/chests.cpp
        ${CMAKE_SOURCE_DIR}/runtime/kernel/guest_format.cpp ${CMAKE_SOURCE_DIR}/runtime/platform/jmpbuf.cpp)
    target_include_directories(ArkeyanWiiuRuntime PRIVATE ${CMAKE_SOURCE_DIR}/runtime ${CMAKE_SOURCE_DIR}/engines ${ARKEYAN_WIIU_GAME_DIR})
    # Its name and version: games/<id>/game.txt.
    set(wiiu_name "Skylanders")
    set(wiiu_version "0.0.0")
    if(EXISTS ${ARKEYAN_WIIU_GAME_DIR}/game.txt)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${ARKEYAN_WIIU_GAME_DIR}/game.txt)
        file(STRINGS ${ARKEYAN_WIIU_GAME_DIR}/game.txt wiiu_name REGEX "^name=")
        file(STRINGS ${ARKEYAN_WIIU_GAME_DIR}/game.txt wiiu_version REGEX "^version=")
        string(REPLACE "name=" "" wiiu_name "${wiiu_name}")
        string(REPLACE "version=" "" wiiu_version "${wiiu_version}")
    endif()
    arkeyan_build_id(${CMAKE_SOURCE_DIR}/runtime/host/log.cpp)
    target_compile_definitions(ArkeyanWiiuRuntime PRIVATE ARKEYAN_GAME_ID="${ARKEYAN_WIIU_GAME}"
        ARKEYAN_VERSION="${PROJECT_VERSION}")
    set_source_files_properties(main.cpp PROPERTIES COMPILE_DEFINITIONS
        "ARKEYAN_WINDOW_TITLE=\"${wiiu_name} WiiU-${wiiu_version}\";ARKEYAN_GAME_VERSION=\"${wiiu_version}\"")
    # Every object of the modules is linked: they replace the weak answers of ppc_wiiu_glue.cpp. As objects: the Linux
    # kit's linker has no --push-state, which CMake's WHOLE_ARCHIVE needs.
    foreach(area Coreinit System Surface Latte Gx2 Snd Input)
        if(TARGET ArkeyanWiiu${area})
            target_sources(ArkeyanWiiuRuntime PRIVATE $<TARGET_OBJECTS:ArkeyanWiiu${area}>)
            target_link_libraries(ArkeyanWiiuRuntime PRIVATE ArkeyanWiiu${area})
        endif()
    endforeach()
    target_link_libraries(ArkeyanWiiuRuntime PRIVATE ArkeyanWiiuLink ArkeyanWiiuRecompLib ArkeyanRecompGpu ArkeyanHostFiles ArkeyanXenonUtils
        SDL3::SDL3-static)
    if(ARKEYAN_KIT_BUILD)
        arkeyan_installed_name(ArkeyanWiiuRuntime ${ARKEYAN_WIIU_GAME})
    endif()
    if(WIN32) # UTF-8 paths: without it a folder with an accent or Cyrillic in its name is not found
        target_sources(ArkeyanWiiuRuntime PRIVATE ${CMAKE_SOURCE_DIR}/runtime/platform/win32/SSARecomp.rc)
    endif()
    arkeyan_quality(ArkeyanWiiuRuntime)
    arkeyan_crash_names(ArkeyanWiiuRuntime)
endif()
