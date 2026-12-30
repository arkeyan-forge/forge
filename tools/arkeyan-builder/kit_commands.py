"""Turns a game-free runtime build tree into the player kit's lib/ and commands/ (tools/make_kit.sh).

    python3 -I kit_commands.py <game id> <runtime build dir> <stub ppc dir> <kit dir> [runtime target]

Run once per game of the kit (docs/release/launcher/kit_contract.md). The commands are the ones CMake/Ninja would run, with the
build machine's paths replaced by ${KIT}, ${CXX}, ${PPC}, ${SRC}, ${OBJ}, ${OUT} and ${OBJECTS} (Arkeyan-Builder). They go to
commands/<game>/. The runtime target's own objects are compiled against the game's ppc_config.h, so they are the game's:
lib/<game>/runtime/. The static libraries (SDL, plume, FFmpeg, ...) are the same for every game: lib/ holds one copy, shared
(a library that differs between games would go to lib/<game>/ and the game's link.args would name it there). The game code
library and the shader cache library are left out (Arkeyan-Builder compiles them from the player's disc and passes them as
${OBJECTS}).
"""
import filecmp
import os
import shlex
import shutil
import subprocess
import sys

game = sys.argv[1]
build, stub, kit = (os.path.abspath(p) for p in sys.argv[2:5])
root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
target = sys.argv[5] if len(sys.argv) > 5 else "ArkeyanRuntime"
wii = target == "ArkeyanWiiRuntime"
wiiu = target == "ArkeyanWiiuRuntime"
arm = not wii and not wiiu and target != "ArkeyanRuntime"  # ARM code (Android, 3DS), its host built without it
recomp = {"ArkeyanWiiRuntime": "ArkeyanWiiRecompLib", "ArkeyanWiiuRuntime": "ArkeyanWiiuRecompLib",
          "ArkeyanRuntime": "ArkeyanRecompLib"}.get(target, target + "Code")


def commands(target):
    out = subprocess.run(["ninja", "-C", build, "-t", "commands", target], check=True, capture_output=True, text=True)
    return out.stdout.splitlines()


def compiler_part(line):
    # "a && b && :" -> the segment that runs the compiler
    for part in line.split(" && "):
        part = part.strip()
        if part.startswith("ccache "):
            part = part[len("ccache "):] # make_kit.sh's KIT_CCACHE=1; the player's compile has no launcher
        if "clang" in part.split(" ")[0] or part.startswith(("/usr/bin/c++", "/opt/zig/zig ")):
            return shlex.split(part)
    raise SystemExit("no compiler command in: " + line)


def write_args(name, args):
    os.makedirs(os.path.join(kit, "commands", game), exist_ok=True)
    with open(os.path.join(kit, "commands", game, name), "w", newline="\n") as f:
        f.write("\n".join(args) + "\n")


def common(args, link=False):
    """Compiler and SDK placeholders, dependency-file flags dropped."""
    result = ["${CXX}"]
    if any(a.startswith("--target=") and "android" in a for a in args):
        # The device's clang (docs/release/launcher/android.md): its name and folder say neither its mode nor its
        # resource folder, and lld is beside it (${LD}).
        result += ["--driver-mode=g++", "-resource-dir", "${KIT}/clang"]
        if link:
            result += ["-fuse-ld=lld", "--ld-path=${LD}"]
    version = next((a.split("=", 1)[1] for a in args if a.startswith("-mmacosx-version-min=")), None)
    if version:
        # The kit is built with Xcode's clang, the player's game with zig, which needs no Xcode. zig's clang writes debug
        # info at -O2 without -g0. The frameworks' stubs: kit_sdk_stubs.py.
        result += ["c++", "-target", "aarch64-macos." + version, "-g0"]
        if link:
            result += ["-F${KIT}/sdk/Frameworks", "-L${KIT}/sdk/lib"]
    frameworks = set()
    i = 1
    while i < len(args):
        a = args[i]
        if a in ("-MD",):
            pass
        elif a.startswith(("-ffile-prefix-map=", "-fmacro-prefix-map=", "-fdebug-prefix-map=")):
            pass # the kit builder's paths; the player's compile has none to hide
        elif a == "-idirafter" and args[i + 1] == "/usr/include":
            i += 1 # the Linux kit image's headers for SDL's configure (tools/make_kit.sh); the game needs none
        elif a in ("-MT", "-MF"):
            i += 1
        elif version and a in ("-arch", "-isysroot"):
            i += 1
        elif version and a.startswith(("-mmacosx-version-min=", "-F")):
            pass
        elif a == "-framework" or args[i:i + 3] == ["-Xlinker", "-weak_framework", "-Xlinker"]:
            words = args[i:i + (2 if a == "-framework" else 4)]
            if words[-1] not in frameworks: # zig names it twice in the program otherwise, which macOS refuses to start
                result += words
            frameworks.add(words[-1])
            i += len(words) - 1
        elif a.startswith("--sysroot="):
            result.append("--sysroot=${KIT}/sysroot")  # the NDK's bionic sysroot, in the Android kit
        elif a == "-Wl,-soname,libmain.so":
            result.append("-Wl,-soname,libgame.so")  # the runtime's own name; the game's APK holds libgame.so
        else:
            result.append(a)
        i += 1
    return result


def compile_args(line, includes):
    includes = {os.path.normpath(path): place for path, place in includes.items()}  # either slash on Windows
    args = common(compiler_part(line))
    result = []
    i = 0
    while i < len(args):
        a = args[i]
        if a == "-o":
            result += ["-o", "${OBJ}"]
            i += 1
        elif a == "-c":
            result += ["-c", "${SRC}"]
            i += 1
        elif a == "-include":
            result += ["-include", includes[os.path.normpath(args[i + 1])]]
            i += 1
        elif a == "-isystem":
            result += [a, includes[os.path.normpath(args[i + 1])]]
            i += 1
        elif a.startswith("-I"):
            result.append("-I" + includes[os.path.normpath(a[2:])])
        else:
            result.append(a)
        i += 1
    return result


simde = os.path.join(root, "thirdparty/XenonRecomp/thirdparty/simde")
guard = os.path.join(root, "ArkeyanRecompLib/indirect_call_guard.h")
gpu = os.path.join(root, "runtime/gpu")

mapping = "arm_func_mapping.cpp" if arm else "ppc_func_mapping.cpp"
ppc_target = recomp if wii or wiiu or arm else "ArkeyanRecompLib/libArkeyanRecompLib.a"
ppc_line = next(l for l in commands(ppc_target) if mapping in l and " -c " in l)
includes = {stub: "${PPC}", simde: "${KIT}/include/simde", guard: "${KIT}/include/indirect_call_guard.h"}
if wii:
    gather = os.path.join(root, "runtime/wii/gather_pipe.h")
    includes[gather] = "${KIT}/include/wii/gather_pipe.h"
    os.makedirs(os.path.join(kit, "include", "wii"), exist_ok=True)
    shutil.copyfile(gather, os.path.join(kit, "include", "wii", "gather_pipe.h"))
if wiiu:
    # The header forced into its files stands beside the guard it includes.
    forced = os.path.join(root, "runtime/wiiu/loader/translated.h")
    includes[forced] = "${KIT}/include/translated.h"
    os.makedirs(os.path.join(kit, "include"), exist_ok=True)
    with open(forced, encoding="utf-8") as source, \
            open(os.path.join(kit, "include", "translated.h"), "w", encoding="utf-8", newline="\n") as copy:
        copy.write(source.read().replace("../../../ArkeyanRecompLib/", ""))
if arm:
    context = os.path.join(root, "tools/armrecomp")
    includes[context] = "${KIT}/include/arm"
    os.makedirs(os.path.join(kit, "include", "arm"), exist_ok=True)
    for header in ("arm_context.h", "arm_lanes.h"):
        shutil.copyfile(os.path.join(context, header), os.path.join(kit, "include", "arm", header))
write_args("compile.args", compile_args(ppc_line, includes))
if not wii and not arm:
    cache_line = next(l for l in commands("ArkeyanRuntime/gpu/libArkeyanShaderCache.a") if "shader_cache.cpp" in l and " -c " in l)
    write_args("shader_cache.args", compile_args(cache_line, {gpu: "${KIT}/include"}))

link_line = commands(target)[-1]
args = common(compiler_part(link_line), link=True)
os.makedirs(os.path.join(kit, "lib", game, "runtime"), exist_ok=True)
result = []
copied = set()
private = set()  # libraries that differ from another game's copy
i = 0
while i < len(args):
    a = args[i]
    if a == "-o":
        result += ["-o", "${OUT}"]
        i += 1
    elif a.startswith("-Wl,--out-implib"):
        pass
    elif a.startswith("${"):
        result.append(a)  # common()'s placeholders
    elif a.endswith("lib" + recomp + ".a"):
        result.append("${OBJECTS}")
    elif a.endswith("libArkeyanShaderCache.a"):
        pass  # shader_cache.o is one of ${OBJECTS}
    elif a.endswith(("guest_layout_record.cpp.o", "guest_layout_record.cpp.obj")):
        pass  # ARKEYAN_LAYOUT_RECORD: the install's own record is one of ${OBJECTS} (make_kit.sh does not build this one)
    elif not a.startswith("-") and a.endswith((".obj", ".o", ".res")):
        name = a.split(target + ".dir/", 1)[-1].replace("/", "_")
        shutil.copyfile(os.path.join(build, a), os.path.join(kit, "lib", game, "runtime", name))
        result.append("${KIT}/lib/" + game + "/runtime/" + name)
    elif not a.startswith("-") and a.endswith(".a"):
        name = os.path.basename(a)
        source = a if os.path.isabs(a) else os.path.join(build, a)
        if name not in copied:
            shared = os.path.join(kit, "lib", name)
            if os.path.exists(shared) and not filecmp.cmp(source, shared, shallow=False):
                os.makedirs(os.path.join(kit, "lib", game), exist_ok=True)
                shutil.copyfile(source, os.path.join(kit, "lib", game, name))
                print("kit_commands: %s differs between games, kept per game" % name)
                copied.add(name)
                private.add(name)
            else:
                shutil.copyfile(source, shared)
                copied.add(name)
        result.append("${KIT}/lib/" + (game + "/" if name in private else "") + name)
    elif ".sdk/usr/lib/lib" in a and a.endswith(".tbd"):
        result.append("-l" + os.path.basename(a)[3:-4])  # macOS SDK library: the compiler driver finds it
    elif "/" in a and not a.startswith("-"):
        raise SystemExit("unexpected path in the link command: " + a)
    else:
        result.append(a)
    i += 1
write_args("link.args", result)
