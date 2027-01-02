# Warnings, sanitizers and tests for our own targets only (runtime, games, engines, host tools).
# Never apply this to ArkeyanRecompLib or any target built from the generated PPC code.
#
# In the root CMakeLists.txt, after the targets exist:
#     include(cmake/Quality.cmake)
#     arkeyan_quality(ArkeyanRuntime)                      # each game executable and each runtime library
#     arkeyan_add_tests(ArkeyanSettingsTest ArkeyanPortalTest ...)   # tests that build by default and run without arguments
#
# Options: -DARKEYAN_WERROR=ON (tools/ci/run.sh), -DARKEYAN_SANITIZE=address|thread|undefined (debug runs, never in a
# kit), -DARKEYAN_FUZZ=ON (the fuzz job of tools/ci/run.sh, Clang only, never in a kit).

option(ARKEYAN_WERROR "Treat warnings as errors in our targets" OFF)
set(ARKEYAN_SANITIZE "" CACHE STRING "Sanitizer for our targets: address, thread, undefined or empty")
option(ARKEYAN_FUZZ "Build the fuzz targets with libFuzzer, AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
set(ARKEYAN_FUZZ_SECONDS 60 CACHE STRING "How long each fuzz test runs with ARKEYAN_FUZZ")
if(ARKEYAN_FUZZ)
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        message(FATAL_ERROR "ARKEYAN_FUZZ needs LLVM's Clang (libFuzzer); ${CMAKE_CXX_COMPILER_ID} has none")
    endif()
    # Every target, so the code under test reports its coverage to the fuzzer; only the fuzz targets link libFuzzer.
    add_compile_options(-fsanitize=fuzzer-no-link,address,undefined -fno-sanitize-recover=undefined
        -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

# enable_testing() does nothing inside a function: it runs here, in the includer's directory.
enable_testing()

function(arkeyan_quality target)
    if(MSVC AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(${target} PRIVATE /W4 /permissive- /wd4100 /wd4201)
        if(ARKEYAN_WERROR)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE
            -Wall -Wextra
            -Wno-unused-parameter          # hook signatures are fixed by the recompiler (ctx, base)
            -Wshadow
            -Wnon-virtual-dtor
            -Woverloaded-virtual
            -Wnull-dereference
            -Wimplicit-fallthrough
            -Wformat=2
            -Wmisleading-indentation
            -Wundef)
        if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            target_compile_options(${target} PRIVATE -Wunreachable-code -Wthread-safety)
        endif()
        if(ARKEYAN_WERROR)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
        if(ARKEYAN_SANITIZE)
            target_compile_options(${target} PRIVATE -fsanitize=${ARKEYAN_SANITIZE} -fno-omit-frame-pointer)
            target_link_options(${target} PRIVATE -fsanitize=${ARKEYAN_SANITIZE})
        endif()
    endif()
endfunction()

# A game executable's functions go in its dynamic symbol table so that a fault report names the recompiled function
# (dladdr), as on macOS. Every game target needs it: a kit's link.args are this link.
function(arkeyan_crash_names target)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR ANDROID)
        set_target_properties(${target} PROPERTIES ENABLE_EXPORTS ON)
    endif()
endfunction()

# The translated game code: only the include folders its own target names. They are in the player's compile command (the
# kit's compile.args), which has no place for the forge's.
function(arkeyan_translated_code target)
    set_target_properties(${target} PROPERTIES INCLUDE_DIRECTORIES "")
endfunction()

function(arkeyan_add_tests)
    foreach(test IN LISTS ARGN)
        if(TARGET ${test})
            arkeyan_quality(${test})
            add_test(NAME ${test} COMMAND ${test})
            set_tests_properties(${test} PROPERTIES TIMEOUT 120)
        endif()
    endforeach()
endfunction()

# Fuzz targets (tests/fuzz/): each has one source <name>_fuzz.cpp defining LLVMFuzzerTestOneInput, and its corpus in
# <name>/ beside it. With ARKEYAN_FUZZ the target is a libFuzzer program and its test fuzzes for ARKEYAN_FUZZ_SECONDS
# (label fuzz; new inputs go to <build>/fuzz/<name>); otherwise it replays the corpus once, as an ordinary test.
function(arkeyan_add_fuzzers)
    foreach(target IN LISTS ARGN)
        get_target_property(sources ${target} SOURCES)
        list(FILTER sources INCLUDE REGEX "_fuzz\\.cpp$")
        get_filename_component(name ${sources} NAME_WE)
        string(REGEX REPLACE "_fuzz$" "" name ${name})
        set(corpus ${CMAKE_CURRENT_SOURCE_DIR}/${name})
        arkeyan_quality(${target})
        if(ARKEYAN_FUZZ)
            target_link_options(${target} PRIVATE -fsanitize=fuzzer)
            set(found ${CMAKE_BINARY_DIR}/fuzz/${name})
            file(MAKE_DIRECTORY ${found})
            add_test(NAME ${target} COMMAND ${target} -max_total_time=${ARKEYAN_FUZZ_SECONDS} -print_final_stats=1
                -artifact_prefix=${CMAKE_BINARY_DIR}/fuzz/${name}- ${found} ${corpus})
            math(EXPR timeout "${ARKEYAN_FUZZ_SECONDS} + 120")
            set_tests_properties(${target} PROPERTIES LABELS fuzz TIMEOUT ${timeout})
        else()
            target_sources(${target} PRIVATE ${CMAKE_SOURCE_DIR}/tests/fuzz/replay.cpp)
            add_test(NAME ${target} COMMAND ${target} ${corpus})
            set_tests_properties(${target} PROPERTIES TIMEOUT 120)
        endif()
        if(NOT TARGET ArkeyanFuzzers)
            add_custom_target(ArkeyanFuzzers)
        endif()
        add_dependencies(ArkeyanFuzzers ${target})
    endforeach()
endfunction()
