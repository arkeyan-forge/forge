# Arkeyan-Builder, the player kit's build driver (docs/tools/arkeyan-builder.md). It reads the disc with the runtime's XDVDFS reader and
# default.xex with XenonUtils (without the disassembler); XenonRecomp and XenosRecomp run as separate programs. Its
# --menu-music decodes the game's menu theme with the runtime's XMA decoder (FFmpeg's WMA Pro, LGPL: cmake/ffmpeg.cmake;
# a phone game's with its MPEG Layer II one,
# the same static FFmpeg as the game's; ARKEYAN_FFMPEG=OFF builds it without, and --menu-music then fails).
if(WIN32)
    # UTF-8 as the process code page, as for the game (SSARecomp.manifest); the kit's version in the exe's details.
    configure_file(arkeyan-builder.rc.in arkeyan-builder.rc @ONLY)
    set(ARKEYAN_BUILDER_PLATFORM ${CMAKE_CURRENT_BINARY_DIR}/arkeyan-builder.rc)
else()
    set(ARKEYAN_BUILDER_PLATFORM "")
endif()
# The HD texture step (hd_textures.h): the pack's DDS writer and content hash are the runtime's own.
set(ARKEYAN_BUILDER_HD_SOURCES hd_upscale.cpp hd_textures.cpp ${CMAKE_SOURCE_DIR}/runtime/host/dds.cpp
    ${CMAKE_SOURCE_DIR}/runtime/host/texture_pack.cpp)
# The Windows compiler arrives as a .zip, inflated in process (toolchain_fetch.cpp): miniz's inflate and CRC-32, the same
# public-domain source as the runtime's ArkeyanMiniz (a library of its own here: the runtime is not part of a tools build).
add_library(ArkeyanBuilderMiniz STATIC ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp/thirdparty/smol-v/testing/external/miniz/miniz.c)
target_compile_definitions(ArkeyanBuilderMiniz PRIVATE MINIZ_NO_STDIO MINIZ_NO_TIME MINIZ_NO_ARCHIVE_APIS MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
target_include_directories(ArkeyanBuilderMiniz SYSTEM INTERFACE ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp/thirdparty/smol-v/testing/external/miniz)
# The game's APK on Android (game_apk.h): built on every system, so its tests run everywhere.
set(ARKEYAN_BUILDER_APK_SOURCES game_apk.cpp apk_package.cpp apk_crypto.cpp)
# The link of a Wii U game's executable (wiiu_build.h): the runtime's own reader and linker.
set(ARKEYAN_BUILDER_WIIU_SOURCES wiiu_build.cpp ${CMAKE_SOURCE_DIR}/consoles/wiiu/loader/rpx.cpp
    ${CMAKE_SOURCE_DIR}/consoles/wiiu/loader/link.cpp)
# The languages step (language_layers.h) reads the Wii's textures.
set(ARKEYAN_BUILDER_LANGUAGE_SOURCES language_layers.cpp ${CMAKE_SOURCE_DIR}/common/wii/gx_texture.cpp)
# consoles/xbox360/guest_layout.cpp: the code layout record's checks, the runtime's own (#72).
add_executable(Arkeyan-Builder main.cpp kit_programs.cpp rso_link.cpp wii_build.cpp ${ARKEYAN_BUILDER_WIIU_SOURCES} android_package.cpp ctr_package.cpp mono_aot.cpp edition.cpp fingerprint.cpp process.cpp sha256.cpp toolchain_fetch.cpp igz_shaders.cpp game_icon.cpp menu_music.cpp shader_cache_literals.cpp compile_budget.cpp
    ${ARKEYAN_BUILDER_HD_SOURCES} ${ARKEYAN_BUILDER_LANGUAGE_SOURCES} ${ARKEYAN_BUILDER_APK_SOURCES} ${CMAKE_SOURCE_DIR}/runtime/host/xex_title.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/guest_layout.cpp ${ARKEYAN_BUILDER_PLATFORM})
target_include_directories(Arkeyan-Builder PRIVATE ${CMAKE_SOURCE_DIR}/runtime ${CMAKE_SOURCE_DIR}/runtime/platform/win32)
target_include_directories(Arkeyan-Builder SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp/thirdparty/xxHash)
target_include_directories(Arkeyan-Builder SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/stb) # stb's own warnings are not ours
target_link_libraries(Arkeyan-Builder PRIVATE ArkeyanHostFiles ArkeyanXenonUtils ArkeyanBuilderMiniz)
target_compile_definitions(Arkeyan-Builder PRIVATE ARKEYAN_BUILDER_VERSION="${ARKEYAN_KIT_VERSION}")
if(WIN32)
    target_compile_definitions(Arkeyan-Builder PRIVATE _WIN32_WINNT=0x0A00) # Windows 10
    target_link_libraries(Arkeyan-Builder PRIVATE winmm winhttp)
endif()
add_executable(ArkeyanVersionResourceTest version_resource_test.cpp accents_test.cpp kit_programs.cpp rso_link.cpp wii_build.cpp ${ARKEYAN_BUILDER_WIIU_SOURCES} android_package.cpp ctr_package.cpp mono_aot.cpp edition.cpp fingerprint.cpp process.cpp sha256.cpp toolchain_fetch.cpp
    igz_shaders.cpp game_icon.cpp menu_music.cpp shader_cache_literals.cpp compile_budget.cpp ${ARKEYAN_BUILDER_HD_SOURCES} ${ARKEYAN_BUILDER_LANGUAGE_SOURCES} ${ARKEYAN_BUILDER_APK_SOURCES}
    ${CMAKE_SOURCE_DIR}/runtime/host/xex_title.cpp ${CMAKE_SOURCE_DIR}/consoles/xbox360/guest_layout.cpp ${ARKEYAN_BUILDER_PLATFORM})
target_include_directories(ArkeyanVersionResourceTest PRIVATE ${CMAKE_SOURCE_DIR}/runtime ${CMAKE_SOURCE_DIR}/runtime/platform/win32)
target_include_directories(ArkeyanVersionResourceTest SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp/thirdparty/xxHash)
target_include_directories(ArkeyanVersionResourceTest SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/stb)
target_link_libraries(ArkeyanVersionResourceTest PRIVATE ArkeyanHostFiles ArkeyanXenonUtils ArkeyanBuilderMiniz)
# No compiler on an Android device either.
if((NOT WIN32 OR CMAKE_HOST_WIN32) AND NOT ANDROID)
    target_compile_definitions(ArkeyanVersionResourceTest PRIVATE ARKEYAN_ACCENTS_COMPILER="${CMAKE_CXX_COMPILER}")
else()
    # A cross compiler cannot run inside the Windows process; Wine can supply a Windows-hosted one explicitly.
    target_compile_definitions(ArkeyanVersionResourceTest PRIVATE ARKEYAN_ACCENTS_COMPILER="")
endif()
if(WIN32)
    target_compile_definitions(ArkeyanVersionResourceTest PRIVATE _WIN32_WINNT=0x0A00)
    target_link_libraries(ArkeyanVersionResourceTest PRIVATE winmm winhttp)
endif()

add_executable(ArkeyanBuilderTest arkeyan_builder_test.cpp igz_shaders.cpp sha256.cpp shader_cache_literals.cpp compile_budget.cpp game_icon.cpp)
target_include_directories(ArkeyanBuilderTest SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/stb
    ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp/thirdparty/xxHash)
target_link_libraries(ArkeyanBuilderTest PRIVATE ArkeyanArtReader)
arkeyan_quality(ArkeyanBuilderTest)
add_test(NAME ArkeyanBuilderTest COMMAND ArkeyanBuilderTest ${CMAKE_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR}/arkeyan-builder-test)
file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/arkeyan-builder-test)
set_tests_properties(ArkeyanBuilderTest PROPERTIES
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/arkeyan-builder-test
    TIMEOUT 120)
# Source metadata is read only; generated fixtures stay in the build folder.
set_property(TEST ArkeyanBuilderTest PROPERTY ENVIRONMENT "ARKEYAN_DATA=${CMAKE_CURRENT_BINARY_DIR}/arkeyan-builder-test/data")
include(${CMAKE_SOURCE_DIR}/cmake/ffmpeg.cmake)
if(ARKEYAN_FFMPEG)
    set_source_files_properties(menu_music.cpp PROPERTIES COMPILE_DEFINITIONS ARKEYAN_FFMPEG)
endif()
arkeyan_setup_ffmpeg(Arkeyan-Builder)
arkeyan_setup_ffmpeg(ArkeyanVersionResourceTest)

# The menu music's readers on synthetic files; with SSA_ISO / GIANTS_ISO / SWAPFORCE_ISO / BATTLEGROUNDS_OBB, each game's theme found on its
# disc and decoded (docs/runtime/host/game_music.md): ./ArkeyanBuilderMusicTest
add_executable(ArkeyanBuilderMusicTest EXCLUDE_FROM_ALL menu_music_test.cpp menu_music.cpp)
target_include_directories(ArkeyanBuilderMusicTest PRIVATE ${CMAKE_SOURCE_DIR}/runtime ${CMAKE_SOURCE_DIR}/runtime/platform/win32)
target_link_libraries(ArkeyanBuilderMusicTest PRIVATE ArkeyanHostFiles)
arkeyan_setup_ffmpeg(ArkeyanBuilderMusicTest)

# Real install steps with synthetic inputs and a fake child runner; never launches a game.
add_executable(ArkeyanBuilderGuardTest install_guard_test.cpp kit_programs.cpp rso_link.cpp wii_build.cpp ${ARKEYAN_BUILDER_WIIU_SOURCES} android_package.cpp ctr_package.cpp mono_aot.cpp edition.cpp fingerprint.cpp process.cpp sha256.cpp toolchain_fetch.cpp igz_shaders.cpp shader_cache_literals.cpp compile_budget.cpp game_icon.cpp menu_music.cpp
    ${ARKEYAN_BUILDER_HD_SOURCES} ${ARKEYAN_BUILDER_LANGUAGE_SOURCES} ${ARKEYAN_BUILDER_APK_SOURCES} ${CMAKE_SOURCE_DIR}/runtime/host/xex_title.cpp
    ${CMAKE_SOURCE_DIR}/consoles/xbox360/guest_layout.cpp ${ARKEYAN_BUILDER_PLATFORM})
target_include_directories(ArkeyanBuilderGuardTest PRIVATE ${CMAKE_SOURCE_DIR}/runtime ${CMAKE_SOURCE_DIR}/runtime/platform/win32)
target_include_directories(ArkeyanBuilderGuardTest SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp/thirdparty/xxHash)
target_include_directories(ArkeyanBuilderGuardTest SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/stb)
target_link_libraries(ArkeyanBuilderGuardTest PRIVATE ArkeyanHostFiles ArkeyanXenonUtils ArkeyanBuilderMiniz)
if(WIN32)
    target_compile_definitions(ArkeyanBuilderGuardTest PRIVATE _WIN32_WINNT=0x0A00)
    target_link_libraries(ArkeyanBuilderGuardTest PRIVATE winmm winhttp)
endif()
# The layout record's case compiles and links the record it writes with this compiler (none in a cross build).
target_compile_definitions(ArkeyanBuilderGuardTest PRIVATE ARKEYAN_XBOX_DIR="${CMAKE_SOURCE_DIR}/consoles/xbox360")
if((NOT WIN32 OR CMAKE_HOST_WIN32) AND NOT ANDROID)
    target_compile_definitions(ArkeyanBuilderGuardTest PRIVATE ARKEYAN_ACCENTS_COMPILER="${CMAKE_CXX_COMPILER}")
else()
    target_compile_definitions(ArkeyanBuilderGuardTest PRIVATE ARKEYAN_ACCENTS_COMPILER="")
endif()
arkeyan_quality(ArkeyanBuilderGuardTest)
add_test(NAME ArkeyanBuilderGuardTest COMMAND ArkeyanBuilderGuardTest ${CMAKE_CURRENT_BINARY_DIR}/install-guard-test)
add_test(NAME ArkeyanWindowsBaselineTest COMMAND ${CMAKE_COMMAND} -E env --unset=ARKEYAN_MINGW_MARCH
    ${CMAKE_COMMAND} -P ${CMAKE_SOURCE_DIR}/tools/arkeyan-builder/windows_baseline_test.cmake)
set_tests_properties(ArkeyanBuilderGuardTest PROPERTIES TIMEOUT 120)
arkeyan_setup_ffmpeg(ArkeyanBuilderGuardTest)

# The edition finder (edition.h): the report and the game.txt image hashes; with SSA_ISO, SWAPFORCE_ISO, TRAPTEAM_ISO
# (each optional), the discs' images and synthetic header-only editions: ./ArkeyanEditionTest <repo> <scratch dir>
foreach(target ArkeyanEditionTest ArkeyanEditionPrints)
    if(target STREQUAL ArkeyanEditionTest)
        add_executable(${target} edition_test.cpp)
    else()
        # Kit time (tools/make_kit.sh): the fingerprints of a game's addresses.h, from our disc, into the kit.
        add_executable(${target} edition_prints.cpp)
    endif()
    target_sources(${target} PRIVATE edition.cpp fingerprint.cpp sha256.cpp
        ${CMAKE_SOURCE_DIR}/runtime/host/xex_title.cpp ${ARKEYAN_BUILDER_PLATFORM})
    target_include_directories(${target} PRIVATE ${CMAKE_SOURCE_DIR}/runtime ${CMAKE_SOURCE_DIR}/runtime/platform/win32)
    target_link_libraries(${target} PRIVATE ArkeyanHostFiles ArkeyanXenonUtils)
    if(WIN32)
        target_compile_definitions(${target} PRIVATE _WIN32_WINNT=0x0A00)
    endif()
    arkeyan_quality(${target})
endforeach()

# The games' APKs on Android (apk_package.h): the signer and the binary manifest on published test vectors, and a
# signed APK read back as a verifier would; tools/android/apk_check.sh checks its sample with the SDK's tools.
add_executable(ArkeyanApkTest apk_test.cpp ${ARKEYAN_BUILDER_APK_SOURCES} sha256.cpp)
arkeyan_quality(ArkeyanApkTest)
add_test(NAME ArkeyanApkTest COMMAND ArkeyanApkTest ${CMAKE_CURRENT_BINARY_DIR}/apk-test)
set_tests_properties(ArkeyanApkTest PROPERTIES TIMEOUT 120)

# Program paths in the kit's bin/ and in Android's native library folder.
add_executable(ArkeyanKitProgramsTest kit_programs_test.cpp kit_programs.cpp)
arkeyan_quality(ArkeyanKitProgramsTest)
add_test(NAME ArkeyanKitProgramsTest COMMAND ArkeyanKitProgramsTest)

# The compiler's download beside the disc steps: the job's thread, its exception, and stopping it.
add_executable(ArkeyanBackgroundTaskTest background_task_test.cpp)
arkeyan_quality(ArkeyanBackgroundTaskTest)
add_test(NAME ArkeyanBackgroundTaskTest COMMAND ArkeyanBackgroundTaskTest)
set_tests_properties(ArkeyanBackgroundTaskTest PROPERTIES TIMEOUT 60)

# The compiler's .zip extraction on invented archives (stored and deflated entries, a bad CRC, paths that leave the folder).
add_executable(ArkeyanToolchainFetchTest toolchain_fetch_test.cpp toolchain_fetch.cpp process.cpp)
target_include_directories(ArkeyanToolchainFetchTest PRIVATE ${CMAKE_SOURCE_DIR}/runtime ${CMAKE_SOURCE_DIR}/runtime/platform/win32)
target_link_libraries(ArkeyanToolchainFetchTest PRIVATE ArkeyanBuilderMiniz)
if(WIN32)
    target_compile_definitions(ArkeyanToolchainFetchTest PRIVATE _WIN32_WINNT=0x0A00)
    target_link_libraries(ArkeyanToolchainFetchTest PRIVATE winhttp)
endif()
arkeyan_quality(ArkeyanToolchainFetchTest)
add_test(NAME ArkeyanToolchainFetchTest COMMAND ArkeyanToolchainFetchTest ${CMAKE_CURRENT_BINARY_DIR}/toolchain-fetch-test)
set_tests_properties(ArkeyanToolchainFetchTest PROPERTIES TIMEOUT 120)

# The HD texture pass on synthetic pictures (analysis, the 2x, BC1/BC3 round trips, the pack file): no game data.
add_executable(ArkeyanHdTexturesTest hd_textures_test.cpp ${ARKEYAN_BUILDER_HD_SOURCES}
    ${CMAKE_SOURCE_DIR}/runtime/host/stb_impl.cpp)
target_include_directories(ArkeyanHdTexturesTest PRIVATE ${CMAKE_SOURCE_DIR}/runtime)
target_include_directories(ArkeyanHdTexturesTest SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/XenosRecomp/thirdparty/xxHash
    ${CMAKE_SOURCE_DIR}/thirdparty/stb)
target_link_libraries(ArkeyanHdTexturesTest PRIVATE ArkeyanHostFiles)
arkeyan_quality(ArkeyanHdTexturesTest)
add_test(NAME ArkeyanHdTexturesTest COMMAND ArkeyanHdTexturesTest ${CMAKE_CURRENT_BINARY_DIR}/hd-textures-test)
set_tests_properties(ArkeyanHdTexturesTest PROPERTIES TIMEOUT 120)

# The languages step on invented archives, sounds, a movie and a font (language_layers.h): no game data.
add_executable(ArkeyanLanguageLayersTest language_layers_test.cpp ${ARKEYAN_BUILDER_LANGUAGE_SOURCES} hd_upscale.cpp
    ${CMAKE_SOURCE_DIR}/runtime/host/stb_impl.cpp)
target_include_directories(ArkeyanLanguageLayersTest PRIVATE ${CMAKE_SOURCE_DIR}/runtime)
target_include_directories(ArkeyanLanguageLayersTest SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/thirdparty/stb)
target_link_libraries(ArkeyanLanguageLayersTest PRIVATE ArkeyanHostFiles)
arkeyan_quality(ArkeyanLanguageLayersTest)
add_test(NAME ArkeyanLanguageLayersTest COMMAND ArkeyanLanguageLayersTest ${CMAKE_CURRENT_BINARY_DIR}/language-layers-test)
set_tests_properties(ArkeyanLanguageLayersTest PROPERTIES TIMEOUT 120)

# Run (process.cpp): a stop ends what the child started, start errors, signals during the wait and the stop signals.
add_executable(ArkeyanBuilderProcessTest process_test.cpp process.cpp)
arkeyan_quality(ArkeyanBuilderProcessTest)
add_test(NAME ArkeyanBuilderProcessTest COMMAND ArkeyanBuilderProcessTest $<TARGET_FILE:ArkeyanBuilderProcessTest>
    ${CMAKE_CURRENT_BINARY_DIR}/process-test)
set_tests_properties(ArkeyanBuilderProcessTest PROPERTIES TIMEOUT 120)

add_executable(ArkeyanRsoLinkTest rso_link_test.cpp rso_link.cpp process.cpp)
arkeyan_quality(ArkeyanRsoLinkTest)
add_test(NAME ArkeyanRsoLinkTest COMMAND ArkeyanRsoLinkTest ${CMAKE_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR}/rso-link-test)
set_tests_properties(ArkeyanRsoLinkTest PROPERTIES TIMEOUT 120)

foreach(target Arkeyan-Builder ArkeyanVersionResourceTest ArkeyanBuilderGuardTest)
    target_link_libraries(${target} PRIVATE tomlplusplus::tomlplusplus)
endforeach()

add_executable(ArkeyanWiiBuilderTest wii_builder_test.cpp wii_build.cpp rso_link.cpp sha256.cpp)
arkeyan_quality(ArkeyanWiiBuilderTest)
add_test(NAME ArkeyanWiiBuilderTest COMMAND ArkeyanWiiBuilderTest ${CMAKE_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR}/wii-builder-test)
set_tests_properties(ArkeyanWiiBuilderTest PROPERTIES TIMEOUT 120)

# Mono's ahead-of-time assembly for LLVM's assembler (mono_aot.h).
add_executable(ArkeyanMonoAotTest mono_aot_test.cpp mono_aot.cpp)
arkeyan_quality(ArkeyanMonoAotTest)
add_test(NAME ArkeyanMonoAotTest COMMAND ArkeyanMonoAotTest)

# The player's Android package (android_package.h): .xapk, .apk with its .obb.
add_executable(ArkeyanAndroidPackageTest android_package_test.cpp android_package.cpp toolchain_fetch.cpp process.cpp sha256.cpp)
target_include_directories(ArkeyanAndroidPackageTest PRIVATE ${CMAKE_SOURCE_DIR}/runtime ${CMAKE_SOURCE_DIR}/runtime/platform/win32)
target_link_libraries(ArkeyanAndroidPackageTest PRIVATE ArkeyanBuilderMiniz)
if(WIN32)
    target_compile_definitions(ArkeyanAndroidPackageTest PRIVATE _WIN32_WINNT=0x0A00)
    target_link_libraries(ArkeyanAndroidPackageTest PRIVATE winhttp)
endif()
arkeyan_quality(ArkeyanAndroidPackageTest)
add_test(NAME ArkeyanAndroidPackageTest COMMAND ArkeyanAndroidPackageTest ${CMAKE_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR}/android-package-test)
set_tests_properties(ArkeyanAndroidPackageTest PROPERTIES TIMEOUT 120)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME ArkeyanKitCommandsTest COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/kit_commands_test.py)
    set_tests_properties(ArkeyanKitCommandsTest PROPERTIES TIMEOUT 120)
    add_test(NAME ArkeyanKitSdkStubsTest COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/kit_sdk_stubs_test.py)
    set_tests_properties(ArkeyanKitSdkStubsTest PROPERTIES TIMEOUT 60)
    # The never-played figures the online matrix makes when it has no dumps (tools/regress/netplay_matrix.sh).
    add_test(NAME ArkeyanBlankFigureToolTest
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/regress/blank_figure_test.py)
    set_tests_properties(ArkeyanBlankFigureToolTest PROPERTIES TIMEOUT 60)
    # The kits' FFmpeg is built again when its recipe changes (tools/ffmpeg/build.sh).
    add_test(NAME ArkeyanFfmpegRecipeTest
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/ffmpeg/build_test.py)
    set_tests_properties(ArkeyanFfmpegRecipeTest PROPERTIES TIMEOUT 60)
    add_test(NAME ArkeyanKitRelinkTest
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/arkeyan-builder/kit_relink_test.py)
    set_tests_properties(ArkeyanKitRelinkTest PROPERTIES TIMEOUT 60)
    # The release's component record, and the compiler pin main.cpp shares with tools/pins.env.
    add_test(NAME ArkeyanSbomTest COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/sbom_test.py)
    set_tests_properties(ArkeyanSbomTest PROPERTIES TIMEOUT 60)
endif()

add_executable(ArkeyanCtrPackageTest ctr_package_test.cpp ctr_package.cpp sha256.cpp)
target_link_libraries(ArkeyanCtrPackageTest PRIVATE ArkeyanHostFiles)
arkeyan_quality(ArkeyanCtrPackageTest)
add_test(NAME ArkeyanCtrPackageTest COMMAND ArkeyanCtrPackageTest ${CMAKE_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR}/ctr-package-test)
set_tests_properties(ArkeyanCtrPackageTest PROPERTIES TIMEOUT 120)
