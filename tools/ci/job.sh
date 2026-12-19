#!/bin/sh
# One check inside the container of tools/ci/run.sh (tools/ci/checks.Dockerfile): format, tidy, linux, sanitizers, tsan
# or windows. The checkout is mounted read only at /repo; format reads it there, the build jobs copy it into their volume
# (/work), so rebuilds are incremental; no game data is copied (private/ stays out). CHANGED lists the changed files
# (format, tidy); TIDY_ALL=1 checks every file of the compile database and only reports.
set -eu

job=${1:?usage: job.sh format|tidy|linux|sanitizers|tsan|fuzz|windows}
# No changed .cpp of ours: tidy has nothing to check, so nothing to build.
if [ "$job" = tidy ] && [ "${TIDY_ALL:-0}" != 1 ] && ! printf '%s\n' "${CHANGED:-}" | grep -E '\.cpp$' |
    grep -qvE '^(thirdparty|private|ArkeyanRecompLib|build)'; then
    echo "clang-tidy: 0 file(s)"
    exit 0
fi
if [ "$job" = format ]; then
    cd /repo
else
    mkdir -p /work/src
    rsync -a --delete --exclude .git --exclude '/build*' --exclude /private --exclude /dist --exclude /.scratch \
        /repo/ /work/src/
    cd /work/src
fi
tests="-DARKEYAN_TESTS_ONLY=ON -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++"
# Left out under amd64 emulation (Rosetta), all run natively by the macos job (2026-11-15): the Toy Box link's timed
# socket exchanges miss their deadlines; Rosetta's posix_spawn starts a missing program and exits it 127 instead of
# returning ENOENT (the builder's process test, 2026-12-17).
emulated='ArkeyanToyboxLinkTest|ArkeyanBuilderProcessTest'
# The tests run four at a time, the timing checks alone (RUN_SERIAL). A test that fails runs once more, alone, at the
# end: a timing check can miss its deadline while the other jobs of tools/ci/run.sh load the machine. By name, as
# --rerun-failed goes by test number and -E numbers the tests otherwise: it ran the wrong tests (ctest 3.28).
# rerun [wrapper...] prints first-fail: per failed test with the load, then flaky: (passed alone) or fail: (failed
# again); tools/ci/run.sh keeps those lines in .scratch/checks/history.tsv.
failed() { cut -d: -f2 /work/build/Testing/Temporary/LastTestsFailed.log 2>/dev/null; }
rerun() {
    first=$(failed)
    [ -n "$first" ] || return 1
    load=$(cut -d' ' -f1 /proc/loadavg)
    printf "first-fail: %s load=$load\n" $first
    rc=0
    "$@" ctest --test-dir /work/build --output-on-failure --no-tests=error -R "^($(echo $first | tr ' ' '|'))\$" || rc=$?
    again=" "; [ $rc -eq 0 ] || again=" $(echo $(failed)) "
    for t in $first; do
        case $again in *" $t "*) echo "fail: $t load=$load" ;; *) echo "flaky: $t load=$load" ;; esac
    done
    return $rc
}

case "$job" in
    format)
        files=$(printf '%s\n' "${CHANGED:-}" | grep -E '\.(cpp|h|hpp)$' |
            grep -vE '^(thirdparty|private|ArkeyanRecompLib|lib)/' || true)
        [ -z "$files" ] || clang-format --dry-run --Werror --style=file $files
        echo "format: $(printf '%s' "$files" | grep -c . || true) file(s)"
        ;;
    tidy)
        cmake -S . -B /work/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo $tests -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
        cmake --build /work/build --parallel 4
        # Changed files must be clean. TIDY_ALL lists the findings of every file by check without failing: the older
        # code still has findings, paid down file by file.
        python3 - <<'PY'
import json, os, subprocess, sys
db = {os.path.relpath(e["file"], os.getcwd()) for e in json.load(open("/work/build/compile_commands.json"))}
ours = {f for f in db if f.endswith(".cpp") and not f.startswith(("thirdparty/", "private/", "ArkeyanRecompLib/", "build"))}
every = os.environ.get("TIDY_ALL") == "1"
files = sorted(ours) if every else sorted(set(os.environ.get("CHANGED", "").split()) & ours)
print(f"clang-tidy: {len(files)} file(s)")
if files and every:
    out = subprocess.run(["run-clang-tidy", "-quiet", "-p", "/work/build"] + files, capture_output=True, text=True).stdout
    found = {line for line in out.split("\n") if ": warning: " in line or ": error: " in line}
    checks = {}
    for line in found:
        name = line.rsplit("[", 1)[-1].rstrip("]") if line.endswith("]") else "other"
        checks[name] = checks.get(name, 0) + 1
    for name, count in sorted(checks.items(), key=lambda item: -item[1]):
        print(f"{count:6} {name}")
    print(f"clang-tidy report: {len(found)} distinct finding(s)")
elif files:
    sys.exit(subprocess.run(["run-clang-tidy", "-quiet", "-p", "/work/build", "-warnings-as-errors=*"] + files).returncode)
PY
        ;;
    linux)
        cmake -S . -B /work/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DARKEYAN_WERROR=ON $tests
        cmake --build /work/build --parallel 4
        ctest --test-dir /work/build --output-on-failure --parallel 4 -E "^($emulated)\$" || rerun
        ;;
    sanitizers)
        cmake -S . -B /work/build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DARKEYAN_SANITIZE=address $tests
        cmake --build /work/build --parallel 4
        # ArkeyanXenonRecompLocalsTest: register locals lose a non-volatile register's setjmp value at -O0 (#649).
        ctest --test-dir /work/build --output-on-failure --parallel 4 -E "^($emulated|ArkeyanXenonRecompLocalsTest)\$" ||
            rerun
        ;;
    fuzz)
        # Each fuzz target (tests/fuzz/) from its corpus for ARKEYAN_FUZZ_SECONDS; a crash leaves its input in
        # /work/build/fuzz/ and fails the job: add it to the target's corpus with the fix.
        cmake -S . -B /work/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DARKEYAN_FUZZ=ON $tests
        cmake --build /work/build --parallel 4 --target ArkeyanFuzzers
        ctest --test-dir /work/build --output-on-failure --parallel 4 -L fuzz
        ;;
    tsan)
        # Rosetta maps itself where ThreadSanitizer's shadow memory must go ("memory layout is incompatible").
        if grep -q /rosetta/ /proc/self/maps; then
            echo "tsan: skipped under Rosetta"
            exit 0
        fi
        # ThreadSanitizer on the tests that run threads (scheduler, allocators, GPU threads, netplay, USB, saves,
        # background tasks), in its own volume: it cannot share a build with AddressSanitizer. ArkeyanGuestThreadTest
        # and ArkeyanAchievementsKernelTest need the translated game code, which the checks never have.
        threaded='ArkeyanSchedulerTest ArkeyanGuestHeapTest ArkeyanHeapViewTest ArkeyanGxThreadTest ArkeyanRingCursorTest
            ArkeyanRingRegistersTest ArkeyanGpuBackendTest ArkeyanNetplayTest ArkeyanNetplayProtocolTest
            ArkeyanNetplaySessionTest ArkeyanNetplaySetupTest ArkeyanNetplayStartupTest ArkeyanPortalUsbTest
            ArkeyanPortalUsbBackendTest ArkeyanSavesTest ArkeyanBackgroundTaskTest ArkeyanAndroidGuestTest'
        cmake -S . -B /work/build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DARKEYAN_SANITIZE=thread $tests
        cmake --build /work/build --parallel 4 --target $threaded
        # A race fails the job, even when a test passes on its second try (a timing check misses its deadline more often
        # in this slower build: it runs once more, alone, as in the other jobs). Each report goes to /work/tsan.<pid>;
        # the known races are in tools/ci/tsan.supp, each with its reason. ASLR off (setarch -R, run.sh allows it): with
        # 32 bits of mmap randomness a mapping can land where ThreadSanitizer's fixed shadow layout expects none. The
        # image has no llvm-symbolizer: addr2line names the reports' lines.
        rm -f /work/tsan.*
        export TSAN_OPTIONS="suppressions=/work/src/tools/ci/tsan.supp log_path=/work/tsan"
        TSAN_OPTIONS="$TSAN_OPTIONS external_symbolizer_path=$(command -v addr2line)"
        norandom="setarch $(uname -m) -R"
        status=0
        $norandom ctest --test-dir /work/build --output-on-failure --no-tests=error --parallel 4 \
            -R "^($(echo $threaded | tr ' ' '|')|ArkeyanGxQueueTest)\$" || rerun $norandom || status=1
        ! ls /work/tsan.* >/dev/null 2>&1 || { cat /work/tsan.*; exit 1; }
        exit $status
        ;;
    windows)
        # The kit's toolchain, not MSVC, so the tests build what players get (tools/build_windows.sh, kit.txt).
        toolchain=$(KIT_DEPS=/work/deps sh tools/ci/fetch_llvm_mingw.sh)
        export WINEPREFIX=/work/wine
        [ -d "$WINEPREFIX/drive_c/windows" ] || xvfb-run -a wineboot -i
        # libc++ and libunwind of llvm-mingw, found by Wine on WINEPATH (Z: is Wine's /).
        export WINEPATH="Z:$(printf '%s' "$toolchain/x86_64-w64-mingw32/bin" | tr / '\\')"
        export CPATH=/work/src/cmake/toolchains/mingw-case
        # The x86-64 baseline instead of the kit's btver2: Rosetta runs some of clang's AVX code wrongly, so an AVX
        # test result here says nothing (ArkeyanUpscaleTest failed under Rosetta and passed under QEMU, one binary).
        # The toolchain sets the flags at a build folder's first configure only: one made before keeps btver2.
        grep -qs -e '-march=x86-64 ' /work/build/CMakeCache.txt || rm -f /work/build/CMakeCache.txt
        cmake -S . -B /work/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DARKEYAN_WERROR=ON -DARKEYAN_TESTS_ONLY=ON \
            -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/x86_64-w64-mingw32-clang.cmake -DLLVM_MINGW_ROOT="$toolchain" \
            -DARKEYAN_MINGW_MARCH=x86-64 -DCMAKE_CROSSCOMPILING_EMULATOR=wine
        cmake --build /work/build --parallel 4
        # Also left out under Wine (2026-11-15), each passing on Windows and run natively by the macos job: file locks
        # and sharing modes (Collection, VersionResource), and Rosetta refusing the write watch's and the memory guard's
        # exception path ("invalid gdt selector index").
        xvfb-run -a ctest --test-dir /work/build --output-on-failure --parallel 4 \
            -E "^($emulated|ArkeyanCollectionTest|ArkeyanVersionResourceTest|ArkeyanWriteWatchTest|ArkeyanMemoryGuardTest)\$" ||
            rerun xvfb-run -a
        ;;
    *) echo "error: unknown job $job" >&2; exit 2 ;;
esac
