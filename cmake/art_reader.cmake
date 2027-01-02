# The figure and collection library and the readers of the disc's pictures: their sources (ARKEYAN_COLLECTION_SOURCES,
# ARKEYAN_ART_SOURCES, used by the runtime's targets) and the ArkeyanArtReader library Arkeyan-Builder links (the game's icon is made
# from the disc's logo). Included by runtime/CMakeLists.txt, and by the root project in its tools-only configuration
# (tools/make_kit.sh builds Arkeyan-Builder that way, without the runtime).
set(ARKEYAN_RUNTIME_DIR ${CMAKE_SOURCE_DIR}/runtime)
set(ARKEYAN_COMMON_DIR ${CMAKE_SOURCE_DIR}/common)
# The figure and collection library (host/figures without the portraits, host/collection), shared with Arkeyan Launcher
# (docs/runtime/host/collection_api.md). The catalogue (common/resources/collection/catalogue.json) is built in.
set(ARKEYAN_CATALOGUE ${CMAKE_SOURCE_DIR}/common/resources/collection/catalogue.json)
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/embedded_catalogue.cpp
    COMMAND ${CMAKE_COMMAND} -DNAME=g_embeddedCatalogue -DINPUT=${ARKEYAN_CATALOGUE}
        -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/embedded_catalogue.cpp -P ${CMAKE_SOURCE_DIR}/common/cmake/embed_file.cmake
    DEPENDS ${CMAKE_SOURCE_DIR}/common/cmake/embed_file.cmake ${ARKEYAN_CATALOGUE}
    COMMENT "Embedding the toy catalogue")
set(ARKEYAN_COLLECTION_SOURCES
    ${ARKEYAN_COMMON_DIR}/host/figures/figure_catalog.cpp
    ${ARKEYAN_COMMON_DIR}/host/figures/figure_crypto.cpp
    ${ARKEYAN_COMMON_DIR}/host/figures/figure_data.cpp
    ${ARKEYAN_COMMON_DIR}/host/figures/figure_tag.cpp
    ${ARKEYAN_COMMON_DIR}/host/collection/catalogue.cpp
    ${ARKEYAN_COMMON_DIR}/host/collection/collection.cpp
    ${ARKEYAN_COMMON_DIR}/host/collection/datadir.cpp
    ${ARKEYAN_COMMON_DIR}/host/collection/game_data.cpp
    ${ARKEYAN_COMMON_DIR}/host/collection/icons.cpp
    ${ARKEYAN_COMMON_DIR}/host/collection/json.cpp
    ${ARKEYAN_COMMON_DIR}/host/collection/portable_pack.cpp
    ${ARKEYAN_COMMON_DIR}/host/collection/progress.cpp
    ${ARKEYAN_COMMON_DIR}/host/collection/save_backup.cpp
    ${ARKEYAN_COMMON_DIR}/host/collection/search.cpp
    ${ARKEYAN_COMMON_DIR}/host/collection/upgrades.cpp
    ${ARKEYAN_COMMON_DIR}/host/log_text.cpp
    ${ARKEYAN_COMMON_DIR}/host/log_verdict.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/embedded_catalogue.cpp)
# Each game's pictures from the player's disc: logo, background, portraits (docs/runtime/host/game_art.md). Where each
# game keeps them is its manifest, games/*/<id>/art.json, every one built in (a new game adds a file, no code).
file(GLOB ARKEYAN_ART_MANIFESTS CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/games/*/*/art.json)
list(SORT ARKEYAN_ART_MANIFESTS)
string(REPLACE ";" "|" ARKEYAN_ART_MANIFEST_LIST "${ARKEYAN_ART_MANIFESTS}")
add_custom_command(OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/embedded_art_manifests.cpp
    COMMAND ${CMAKE_COMMAND} "-DINPUTS=${ARKEYAN_ART_MANIFEST_LIST}" -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/art_manifests.json
        -P ${CMAKE_SOURCE_DIR}/common/cmake/join_json.cmake
    COMMAND ${CMAKE_COMMAND} -DNAME=g_embeddedArtManifests -DINPUT=${CMAKE_CURRENT_BINARY_DIR}/art_manifests.json
        -DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/embedded_art_manifests.cpp -P ${CMAKE_SOURCE_DIR}/common/cmake/embed_file.cmake
    DEPENDS ${CMAKE_SOURCE_DIR}/common/cmake/join_json.cmake ${CMAKE_SOURCE_DIR}/common/cmake/embed_file.cmake ${ARKEYAN_ART_MANIFESTS}
    COMMENT "Embedding the art manifests" VERBATIM)
set(ARKEYAN_ART_SOURCES
    ${ARKEYAN_COMMON_DIR}/host/art/alchemy_archive.cpp
    ${ARKEYAN_COMMON_DIR}/host/art/cafe_texture.cpp
    ${ARKEYAN_COMMON_DIR}/host/art/disc_languages.cpp
    ${ARKEYAN_COMMON_DIR}/host/art/etc1.cpp
    ${ARKEYAN_COMMON_DIR}/host/art/game_art.cpp
    ${ARKEYAN_COMMON_DIR}/host/art/game_text.cpp
    ${ARKEYAN_COMMON_DIR}/host/art/lux_images.cpp
    ${ARKEYAN_COMMON_DIR}/host/art/stfs.cpp
    ${ARKEYAN_COMMON_DIR}/host/art/pkz.cpp
    ${ARKEYAN_COMMON_DIR}/host/art/unity_assets.cpp
    ${ARKEYAN_COMMON_DIR}/host/art/xenos_texture.cpp
    ${ARKEYAN_COMMON_DIR}/wii/gx_texture.cpp # a Wii disc's pictures (pkz.h; ArkeyanWii takes it from here)
    ${ARKEYAN_COMMON_DIR}/wiiu/surface/layout.cpp # a Wii U game's (cafe_texture.h)
    ${ARKEYAN_COMMON_DIR}/wiiu/surface/tiling.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/embedded_art_manifests.cpp)

# The pictures' readers as a library, for Arkeyan-Builder (the game's icon is made from the disc's logo: tools/arkeyan-builder).
add_library(ArkeyanArtReader STATIC ${ARKEYAN_RUNTIME_DIR}/host/launcher_config.cpp ${ARKEYAN_ART_SOURCES} ${ARKEYAN_COLLECTION_SOURCES})
target_include_directories(ArkeyanArtReader PUBLIC ${ARKEYAN_RUNTIME_DIR})
target_include_directories(ArkeyanArtReader SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/stb) # a dashboard backdrop is a JPEG
target_link_libraries(ArkeyanArtReader PUBLIC SDL3::SDL3-static)

# A Wii disc's RVZ image (disc/wii_disc.h), read by vfs.cpp, zstd unpacking its groups; a Wii U
# game's folders (disc/wiiu_title.h); a 3DS game's files (disc/ctr.h).
set(ARKEYAN_DISC_SOURCES ${ARKEYAN_RUNTIME_DIR}/disc/languages.cpp ${ARKEYAN_RUNTIME_DIR}/disc/layer.cpp
    ${ARKEYAN_COMMON_DIR}/disc/rvz.cpp ${ARKEYAN_COMMON_DIR}/disc/sha1.cpp
    ${ARKEYAN_COMMON_DIR}/disc/wii_disc.cpp ${ARKEYAN_RUNTIME_DIR}/disc/wiiu_title.cpp ${ARKEYAN_RUNTIME_DIR}/disc/wua.cpp
    ${ARKEYAN_COMMON_DIR}/disc/ctr.cpp)
# The disc reader and the host OS layer, built once for the unit tests and Arkeyan-Builder instead of into each target.
# ArkeyanArtReader is the collection library too: the tests link it rather than compile ARKEYAN_COLLECTION_SOURCES.
if(WIN32)
    add_library(ArkeyanHostFiles STATIC ${ARKEYAN_RUNTIME_DIR}/vfs.cpp ${ARKEYAN_DISC_SOURCES} ${ARKEYAN_RUNTIME_DIR}/platform/platform_win32.cpp)
    target_compile_definitions(ArkeyanHostFiles PRIVATE _WIN32_WINNT=0x0A00) # Windows 10 (CreateFile2)
    target_link_libraries(ArkeyanHostFiles PUBLIC winmm) # timeBeginPeriod
else()
    add_library(ArkeyanHostFiles STATIC ${ARKEYAN_RUNTIME_DIR}/vfs.cpp ${ARKEYAN_DISC_SOURCES} ${ARKEYAN_RUNTIME_DIR}/platform/platform_posix.cpp)
endif()
target_link_libraries(ArkeyanHostFiles PUBLIC ArkeyanArtReader) # vfs.cpp reads the portable game's pack
target_link_libraries(ArkeyanHostFiles PRIVATE libzstd_static)
