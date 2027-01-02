"""Kit recipes from synthetic Ninja trees; no compiler or translated code is run."""
import pathlib
import shlex
import subprocess
import sys
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "tools/arkeyan-builder/kit_commands.py"


class KitCommandsTest(unittest.TestCase):
    def tree(self, folder, wii, android=False, macos=False):
        build = folder / ("wii build" if wii else "xbox build")
        stub = folder / "stub headers"
        build.mkdir()
        stub.mkdir(exist_ok=True)
        target = "ArkeyanWiiRuntime" if wii else "ArkeyanRuntime"
        recomp = "ArkeyanWiiRecompLib" if wii else "ArkeyanRecompLib"
        archive = "libArkeyanWiiRecompLib.a" if wii else "ArkeyanRecompLib/libArkeyanRecompLib.a"
        obj = "CMakeFiles/" + target + ".dir/runtime/main.cpp.o"
        simde = str(ROOT / "thirdparty/XenonRecomp/thirdparty/simde")
        includes = ["-isystem", str(stub), "-isystem", simde] if wii else ["-I" + str(stub), "-I" + simde]
        forced = ROOT / ("consoles/wii/gather_pipe.h" if wii else "runtime/indirect_call_guard.h")
        # The NDK's compiler: its target and sysroot, and the runtime as a shared library (libmain.so).
        ndk = ["--target=aarch64-none-linux-android28", "--sysroot=/ndk/sysroot"] if android else []
        if macos: # Xcode's clang, on the kit's machine only
            ndk = ["-arch", "arm64", "-isysroot", "/Xcode/MacOSX.sdk", "-mmacosx-version-min=26.0"]
        compile_command = ["/tool/clang++", *ndk, *includes, "-O2", "-MD", "-MT", "mapping.o", "-MF", "mapping.d",
                           "-include", str(forced), "-o", "mapping.o", "-c", str(stub / "ppc_func_mapping.cpp")]
        link_command = ["/tool/clang++", *ndk, obj, "-o", "Synthetic Racing", archive, "libShared.a"]
        if android:
            link_command = ["/tool/clang++", *ndk, "-shared", "-Wl,-soname,libmain.so", obj, "-o", "libmain.so",
                            archive, "libShared.a", "-latomic", "-lm"]
        if macos:
            link_command += ["-framework", "Metal", "-F/Xcode/Frameworks", "-framework", "IOKit", "-framework", "Metal",
                             "-Xlinker", "-weak_framework", "-Xlinker", "CoreHaptics"]
        rules = ["rule compile", "  command = " + shlex.join(compile_command),
                 "rule link", "  command = " + shlex.join(link_command),
                 "rule ready", "  command = unused",
                 "build mapping.o: compile", "build " + archive + ": ready mapping.o",
                 "build " + obj + ": ready", "build libShared.a: ready"]
        if not wii:
            cache = "ArkeyanRuntime/gpu/libArkeyanShaderCache.a"
            cache_command = ["/tool/clang++", "-I" + str(ROOT / "runtime/gpu"), "-O2", "-o", "cache.o",
                             "-c", str(stub / "shader_cache.cpp")]
            rules += ["rule cache", "  command = " + shlex.join(cache_command),
                      "build cache.o: cache", "build " + cache + ": ready cache.o"]
            rules[3] += " " + cache
        rules += ["build " + target + ": link " + archive + " " + obj + " libShared.a"]
        if wii:
            rules += ["build " + recomp + ": phony " + archive]
        (build / "build.ninja").write_text("\n".join(rules) + "\n")
        (build / obj).parent.mkdir(parents=True)
        (build / obj).write_bytes(b"synthetic runtime")
        (build / "libShared.a").write_bytes(b"synthetic shared library")
        return build, stub, target

    def pack(self, game, build, stub, kit, target=None):
        result = subprocess.run([sys.executable, "-I", str(SCRIPT), game, str(build), str(stub), str(kit),
                                 *([target] if target else [])], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_xbox_and_wii(self):
        with tempfile.TemporaryDirectory(prefix="kit-recipes-") as temp:
            folder = pathlib.Path(temp)
            kit = folder / "kit folder"
            build, stub, _ = self.tree(folder, False)
            self.pack("synthetic", build, stub, kit)
            commands = kit / "commands/synthetic"
            self.assertEqual((commands / "compile.args").read_text(),
                             "${CXX}\n-I${PPC}\n-I${KIT}/include/simde\n-O2\n-include\n"
                             "${KIT}/include/indirect_call_guard.h\n-o\n${OBJ}\n-c\n${SRC}\n")
            self.assertEqual((commands / "shader_cache.args").read_text(),
                             "${CXX}\n-I${KIT}/include\n-O2\n-o\n${OBJ}\n-c\n${SRC}\n")
            self.assertEqual((commands / "link.args").read_text(),
                             "${CXX}\n${KIT}/lib/synthetic/runtime/runtime_main.cpp.o\n-o\n${OUT}\n"
                             "${OBJECTS}\n${KIT}/lib/libShared.a\n")
            before = {p.relative_to(kit): p.read_bytes() for p in kit.rglob("*") if p.is_file()}
            build, stub, target = self.tree(folder, True)
            self.pack("racing", build, stub, kit, target)
            for path, content in before.items():
                self.assertEqual((kit / path).read_bytes(), content)
            commands = kit / "commands/racing"
            self.assertEqual((commands / "compile.args").read_text(),
                             "${CXX}\n-isystem\n${PPC}\n-isystem\n${KIT}/include/simde\n-O2\n-include\n"
                             "${KIT}/include/wii/gather_pipe.h\n-o\n${OBJ}\n-c\n${SRC}\n")
            self.assertEqual((commands / "link.args").read_text(),
                             "${CXX}\n${KIT}/lib/racing/runtime/runtime_main.cpp.o\n-o\n${OUT}\n"
                             "${OBJECTS}\n${KIT}/lib/libShared.a\n")
            self.assertFalse((commands / "shader_cache.args").exists())
            self.assertEqual((kit / "include/wii/gather_pipe.h").read_bytes(),
                             (ROOT / "consoles/wii/gather_pipe.h").read_bytes())
            self.assertEqual((kit / "lib/racing/runtime/runtime_main.cpp.o").read_bytes(), b"synthetic runtime")
            (build / "libShared.a").write_bytes(b"different library")
            self.pack("racing", build, stub, kit, target)
            self.assertIn("${KIT}/lib/racing/libShared.a\n", (commands / "link.args").read_text())
            self.assertEqual((kit / "lib/libShared.a").read_bytes(), b"synthetic shared library")
            self.assertEqual((kit / "lib/racing/libShared.a").read_bytes(), b"different library")

    def test_wii_u(self):
        with tempfile.TemporaryDirectory(prefix="kit-recipes-") as temp:
            folder = pathlib.Path(temp)
            build, stub, kit = folder / "build", folder / "stub", folder / "kit"
            for path in (build, stub):
                path.mkdir()
            simde = str(ROOT / "thirdparty/XenonRecomp/thirdparty/simde")
            obj = "CMakeFiles/ArkeyanWiiuRuntime.dir/main.cpp.o"
            code, cache = "libArkeyanWiiuRecompLib.a", "ArkeyanRuntime/gpu/libArkeyanShaderCache.a"
            forced = str(ROOT / "consoles/wiiu/loader/translated.h")
            commands = {"compile": ["/tool/clang++", "-isystem", str(stub), "-isystem", simde, "-include", forced, "-O2",
                                    "-o", "mapping.o", "-c", str(stub / "ppc_func_mapping.cpp")],
                        "cache": ["/tool/clang++", "-I" + str(ROOT / "runtime/gpu"), "-O2", "-o", "cache.o", "-c",
                                  str(stub / "shader_cache.cpp")],
                        "link": ["/tool/clang++", obj, "-o", "Synthetic", code, cache, "-Wl,--whole-archive",
                                 "libArea.a", "-Wl,--no-whole-archive"]}
            (build / "build.ninja").write_text("\n".join(
                [line for name, command in commands.items()
                 for line in ("rule " + name, "  command = " + shlex.join(command))] + [
                    "rule ready", "  command = unused", "build mapping.o: compile", "build cache.o: cache",
                    "build " + code + ": ready mapping.o", "build " + cache + ": ready cache.o",
                    "build " + obj + ": ready", "build libArea.a: ready",
                    "build ArkeyanWiiuRecompLib: phony " + code,
                    "build ArkeyanWiiuRuntime: link " + " ".join((code, cache, obj, "libArea.a"))]) + "\n")
            (build / obj).parent.mkdir(parents=True)
            (build / obj).write_bytes(b"synthetic host")
            (build / "libArea.a").write_bytes(b"synthetic area")
            self.pack("synthetic", build, stub, kit, "ArkeyanWiiuRuntime")
            commands = kit / "commands/synthetic"
            self.assertEqual((commands / "compile.args").read_text(),
                             "${CXX}\n-isystem\n${PPC}\n-isystem\n${KIT}/include/simde\n-include\n"
                             "${KIT}/include/translated.h\n-O2\n-o\n${OBJ}\n-c\n${SRC}\n")
            self.assertIn('#include "indirect_call_guard.h"', (kit / "include/translated.h").read_text())
            self.assertEqual((commands / "shader_cache.args").read_text(),
                             "${CXX}\n-I${KIT}/include\n-O2\n-o\n${OBJ}\n-c\n${SRC}\n")
            self.assertEqual((commands / "link.args").read_text(),
                             "${CXX}\n${KIT}/lib/synthetic/runtime/main.cpp.o\n-o\n${OUT}\n${OBJECTS}\n"
                             "-Wl,--whole-archive\n${KIT}/lib/libArea.a\n-Wl,--no-whole-archive\n")

    def test_android(self):
        with tempfile.TemporaryDirectory(prefix="kit-recipes-") as temp:
            folder = pathlib.Path(temp)
            kit = folder / "kit"
            build, stub, _ = self.tree(folder, False, android=True)
            self.pack("synthetic", build, stub, kit)
            commands = kit / "commands/synthetic"
            # The device's clang: g++ mode and its resource folder (its name and folder say neither), the kit's
            # sysroot, lld beside it; the library is libgame.so (the game's APK, game_apk.h).
            device = "${CXX}\n--driver-mode=g++\n-resource-dir\n${KIT}/clang\n"
            target = "--target=aarch64-none-linux-android28\n--sysroot=${KIT}/sysroot\n"
            self.assertEqual((commands / "compile.args").read_text(),
                             device + target + "-I${PPC}\n-I${KIT}/include/simde\n-O2\n-include\n"
                             "${KIT}/include/indirect_call_guard.h\n-o\n${OBJ}\n-c\n${SRC}\n")
            self.assertEqual((commands / "link.args").read_text(),
                             device + "-fuse-ld=lld\n--ld-path=${LD}\n" + target +
                             "-shared\n-Wl,-soname,libgame.so\n${KIT}/lib/synthetic/runtime/runtime_main.cpp.o\n"
                             "-o\n${OUT}\n${OBJECTS}\n${KIT}/lib/libShared.a\n-latomic\n-lm\n")

    def test_macos(self):
        with tempfile.TemporaryDirectory(prefix="kit-recipes-") as temp:
            folder = pathlib.Path(temp)
            kit = folder / "kit"
            build, stub, _ = self.tree(folder, False, macos=True)
            self.pack("synthetic", build, stub, kit)
            commands = kit / "commands/synthetic"
            # The player's compiler is zig, which needs no Xcode: no SDK, the frameworks' stubs from the kit, and each
            # framework once (macOS does not start a program that names one twice).
            compiler = "${CXX}\nc++\n-target\naarch64-macos.26.0\n-g0\n"
            self.assertEqual((commands / "compile.args").read_text(),
                             compiler + "-I${PPC}\n-I${KIT}/include/simde\n-O2\n-include\n"
                             "${KIT}/include/indirect_call_guard.h\n-o\n${OBJ}\n-c\n${SRC}\n")
            self.assertEqual((commands / "link.args").read_text(),
                             compiler + "-F${KIT}/sdk/Frameworks\n-L${KIT}/sdk/lib\n"
                             "${KIT}/lib/synthetic/runtime/runtime_main.cpp.o\n-o\n${OUT}\n${OBJECTS}\n"
                             "${KIT}/lib/libShared.a\n-framework\nMetal\n-framework\nIOKit\n"
                             "-Xlinker\n-weak_framework\n-Xlinker\nCoreHaptics\n")

    def test_arm_games(self):
        for target in ("ArkeyanBattlegrounds", "ArkeyanLostIslands", "ArkeyanSpyro3ds"):
            with self.subTest(target=target):
                self.arm_game(target)

    def arm_game(self, target):
        with tempfile.TemporaryDirectory(prefix="kit-recipes-") as temp:
            folder = pathlib.Path(temp)
            build, stub, kit = folder / "build", folder / "stub", folder / "kit"
            for path in (build, stub):
                path.mkdir()
            archive = "lib" + target + "Code.a"
            obj = "CMakeFiles/" + target + ".dir/main.cpp.o"
            compile_command = ["/tool/clang++", "-I" + str(stub), "-I" + str(ROOT / "tools/recompilers/armrecomp"), "-O2",
                               "-o", "mapping.o", "-c", str(stub / "arm_func_mapping.cpp")]
            link_command = ["/tool/clang++", obj, "-o", "Synthetic", archive]
            (build / "build.ninja").write_text("\n".join([
                "rule compile", "  command = " + shlex.join(compile_command),
                "rule link", "  command = " + shlex.join(link_command),
                "rule ready", "  command = unused",
                "build mapping.o: compile", "build " + archive + ": ready mapping.o", "build " + obj + ": ready",
                "build " + target + "Code: phony " + archive,
                "build " + target + ": link " + archive + " " + obj]) + "\n")
            (build / obj).parent.mkdir(parents=True)
            (build / obj).write_bytes(b"synthetic host")
            self.pack("synthetic", build, stub, kit, target)
            commands = kit / "commands/synthetic"
            self.assertEqual((commands / "compile.args").read_text(),
                             "${CXX}\n-I${PPC}\n-I${KIT}/include/arm\n-O2\n-o\n${OBJ}\n-c\n${SRC}\n")
            self.assertEqual((commands / "link.args").read_text(),
                             "${CXX}\n${KIT}/lib/synthetic/runtime/main.cpp.o\n-o\n${OUT}\n${OBJECTS}\n")
            self.assertFalse((commands / "shader_cache.args").exists())
            # Nothing else: a header there hides the system's of the same name.
            self.assertEqual({header.name for header in (kit / "include/arm").iterdir()}, {"arm_context.h", "arm_lanes.h"})
            for header in (ROOT / "tools/recompilers/armrecomp/arm_context.h", ROOT / "tools/recompilers/armrecomp/arm_lanes.h"):
                self.assertEqual((kit / "include/arm" / header.name).read_bytes(), header.read_bytes())


if __name__ == "__main__":
    unittest.main()
