# Windows x64 cross-compilation with llvm-mingw (clang, lld, libc++, UCRT): https://github.com/mstorsjo/llvm-mingw
# Tested with release 20260922 on macOS. The generated game code needs clang (__builtin_assume,
# __builtin_rotateleft*), so GCC-based mingw-w64 cannot build it.
#
#   cmake -S . -B build-win64 -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/x86_64-w64-mingw32-clang.cmake \
#         -DLLVM_MINGW_ROOT=<extracted llvm-mingw release> -DCMAKE_BUILD_TYPE=Release
#
# Without LLVM_MINGW_ROOT the x86_64-w64-mingw32-* tools are taken from PATH.

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR AMD64)

set(LLVM_MINGW_ROOT "${LLVM_MINGW_ROOT}" CACHE PATH "llvm-mingw installation directory")
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES LLVM_MINGW_ROOT)

set(ARKEYAN_MINGW_TRIPLE x86_64-w64-mingw32)
if(LLVM_MINGW_ROOT)
    set(ARKEYAN_MINGW_TOOL_PREFIX "${LLVM_MINGW_ROOT}/bin/${ARKEYAN_MINGW_TRIPLE}")
    set(CMAKE_FIND_ROOT_PATH "${LLVM_MINGW_ROOT}/${ARKEYAN_MINGW_TRIPLE}")
else()
    set(ARKEYAN_MINGW_TOOL_PREFIX "${ARKEYAN_MINGW_TRIPLE}")
endif()

if(CMAKE_HOST_WIN32)
    set(ARKEYAN_MINGW_EXE .exe) # a Windows-hosted llvm-mingw
endif()
set(CMAKE_C_COMPILER "${ARKEYAN_MINGW_TOOL_PREFIX}-clang${ARKEYAN_MINGW_EXE}")
set(CMAKE_CXX_COMPILER "${ARKEYAN_MINGW_TOOL_PREFIX}-clang++${ARKEYAN_MINGW_EXE}")
set(CMAKE_RC_COMPILER "${ARKEYAN_MINGW_TOOL_PREFIX}-windres${ARKEYAN_MINGW_EXE}")

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# CPU baseline: x86-64-v2 (SSE4.2 and POPCNT), matching the Linux kit and supporting older desktop CPUs.
# -mno-incremental-linker-compatible: no build time in the COFF object header, so the same source gives the same bytes.
# ARKEYAN_MINGW_MARCH: x86-64-v2 (default) or x86-64 for the checks (tools/ci/job.sh), which run the
# Windows tests under Rosetta: it executes some of clang's AVX code wrongly (a test built with btver2 failed there and
# passed under QEMU, the same binary).
if(NOT ARKEYAN_MINGW_MARCH)
    if(DEFINED ENV{ARKEYAN_MINGW_MARCH})
        set(ARKEYAN_MINGW_MARCH "$ENV{ARKEYAN_MINGW_MARCH}")
    else()
        set(ARKEYAN_MINGW_MARCH x86-64-v2)
    endif()
endif()
set(ENV{ARKEYAN_MINGW_MARCH} "${ARKEYAN_MINGW_MARCH}")
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES ARKEYAN_MINGW_MARCH)
set(CMAKE_C_FLAGS_INIT "-march=${ARKEYAN_MINGW_MARCH} -mno-incremental-linker-compatible")
set(CMAKE_CXX_FLAGS_INIT "-march=${ARKEYAN_MINGW_MARCH} -mno-incremental-linker-compatible")

# Self-contained executable: libc++, libunwind and winpthreads are linked in; only system DLLs and the UCRT remain.
# --no-insert-timestamp: no link time in the PE header (reproducible executables).
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static -Wl,--no-insert-timestamp")
