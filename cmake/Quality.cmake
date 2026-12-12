# Warnings, sanitizers and tests for our own targets only (runtime, games, engines, host tools).
# Never apply this to ArkeyanRecompLib or any target built from the generated PPC code.
#
# In the root CMakeLists.txt, after the targets exist:
#     include(cmake/Quality.cmake)
#     arkeyan_quality(ArkeyanRuntime)                      # each game executable and each runtime library
#     arkeyan_add_tests(ArkeyanSettingsTest ArkeyanPortalTest ...)   # tests that build by default and run without arguments
#
# Options: -DARKEYAN_WERROR=ON (tools/ci/run.sh), -DARKEYAN_SANITIZE=address|thread|undefined (debug runs, never in a kit).
# -DARKEYAN_COVERAGE=ON: Clang source-based coverage (tools/ci/run.sh --only coverage), never in a kit.

option(ARKEYAN_WERROR "Treat warnings as errors in our targets" OFF)
option(ARKEYAN_COVERAGE "Clang source-based coverage for our targets" OFF)
set(ARKEYAN_SANITIZE "" CACHE STRING "Sanitizer for our targets: address, thread, undefined or empty")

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
        if(ARKEYAN_COVERAGE AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            target_compile_options(${target} PRIVATE -fprofile-instr-generate -fcoverage-mapping)
            target_link_options(${target} PRIVATE -fprofile-instr-generate)
        endif()
    endif()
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
