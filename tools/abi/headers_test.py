"""Public Wii declarations from invented host sources; no translation or disc is read."""
import importlib.util
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch


SPEC = importlib.util.spec_from_file_location("headers", Path(__file__).with_name("headers.py"))
headers = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(headers)


class PublicHeadersTest(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="public-headers-")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)

    def source(self, name, text):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        return path

    def test_scan_and_declaration_form(self):
        sources = [self.source("consoles/wii/host.cpp", '''
sub_10000020(ctx, base);
PPC_EXTERN_FUNC(sub_10000010);
sub_10000020(ctx, base);
// sub_20000000(ctx, base);
/* sub_20000001 */
const char* diagnostic = "sub_20000002 // not code";
auto character = '\\"';
sub_10000030(ctx, base);
prefix_sub_20000003(ctx, base);
sub_200000040(ctx, base);
sub_20000005_suffix(ctx, base);
sub_XXXXXXX(ctx, base);
'''), self.source("games/racing/racing/addresses.h", '''
#define GAME_HOOK_First sub_10000010
#define GAME_HOOK_Second sub_100000aB
// #define GAME_HOOK_Unused sub_20000006
''')]
        names = headers.guest_names(sources)
        self.assertEqual(names, {"sub_10000010", "sub_10000020", "sub_10000030", "sub_100000aB"})
        self.assertEqual(headers.shared_header(names),
                         '#pragma once\n\n#include "ppc_config.h"\n#include "ppc_context.h"\n\n'
                         'PPC_EXTERN_FUNC(sub_10000010);\nPPC_EXTERN_FUNC(sub_10000020);\n'
                         'PPC_EXTERN_FUNC(sub_10000030);\nPPC_EXTERN_FUNC(sub_100000aB);\n')
        self.assertEqual(headers.shared_header(set()),
                         '#pragma once\n\n#include "ppc_config.h"\n#include "ppc_context.h"\n\n')

    def test_source_walk_prunes_translation_and_private_directories(self):
        def walk(root):
            directories = ["ppc", "private", "nested"]
            yield str(root), directories, ["host.cpp", "host.h", "notes.md", "disc.bin", "config.toml"]
            self.assertEqual(directories, ["nested"])
            yield str(root / "nested"), [], ["extra.inl"]

        with patch.object(headers.os, "walk", side_effect=walk):
            self.assertEqual(list(headers.wii_sources()), [
                Path("consoles/wii/host.cpp"), Path("consoles/wii/host.h"), Path("consoles/wii/nested/extra.inl"),
                Path("games/racing/racing/host.cpp"), Path("games/racing/racing/host.h"), Path("games/racing/racing/nested/extra.inl")])

    def test_emit_rescans_new_hooks_and_writes_only_public_headers(self):
        source = self.source("games/racing/racing/addresses.h", "#define GAME_HOOK_First sub_10000010\n")
        output = self.root / "public"

        def emit(emitter, config, destination):
            destination.mkdir(exist_ok=True)
            (destination / "ppc_config.h").write_text("public policy\n")
            (destination / "ppc_context.h").write_text("public context\n")

        with patch.object(headers, "emit", side_effect=emit), \
                patch.object(headers, "config_for", return_value=self.root / "policy.toml"), \
                patch.object(headers, "wii_sources", return_value=[source]):
            headers.emit_game("racing", None, output)
            self.assertEqual(headers.declared_names(output / "ppc_recomp_shared.h"), {"sub_10000010"})
            source.write_text(source.read_text() + "#define GAME_HOOK_New sub_10000020\n")
            headers.emit_game("racing", None, output)
            self.assertEqual(headers.declared_names(output / "ppc_recomp_shared.h"),
                             {"sub_10000010", "sub_10000020"})
        self.assertEqual({path.name for path in output.iterdir()},
                         {"ppc_config.h", "ppc_context.h", "ppc_recomp_shared.h"})

    def test_shared_declarations_must_be_a_subset_of_translation(self):
        public, translated = self.root / "public", self.root / "translated"
        for folder in (public, translated):
            folder.mkdir()
            (folder / "ppc_config.h").write_text("#define PPC_CONFIG_PAIRED_SINGLES\n")
            (folder / "ppc_context.h").write_text("synthetic context\n")
        (public / "ppc_recomp_shared.h").write_text(headers.shared_header({"sub_10000010"}))
        shared = translated / "ppc_recomp_shared.h"
        shared.write_text(headers.shared_header({"sub_10000010", "sub_10000020"}))
        with patch.object(headers, "probe", return_value=b"synthetic ABI"):
            headers.compare_headers(public, translated, "unused", self.root)
            for contents in (headers.shared_header({"sub_10000020"}),
                             "// PPC_EXTERN_FUNC(sub_10000010);\n", "sub_10000010(ctx, base);\n"):
                shared.write_text(contents)
                with self.assertRaises(headers.Failure):
                    headers.compare_headers(public, translated, "unused", self.root)
            shared.unlink()
            with self.assertRaises(OSError):
                headers.compare_headers(public, translated, "unused", self.root)

    @unittest.skipUnless(shutil.which("clang++"), "host compiler unavailable")
    def test_public_runtime_resolves_bounds_from_translated_objects(self):
        # Invented bounds: the runtime has none, while each translated object supplies the same weak accessors.
        translated = self.root / "translated"
        translated.mkdir()
        (translated / "ppc_config.h").write_text(
            "#pragma once\n#define PPC_IMAGE_BASE 0x1000ull\n#define PPC_IMAGE_SIZE 0x2000ull\n"
            "#define PPC_CODE_BASE 0x1100ull\n#define PPC_CODE_SIZE 0x100ull\n")
        mapping = self.source("mapping.cpp", "// The forced include supplies the accessors.\n")
        public = self.source("public.cpp", '''
#define PPC_CONFIG_H_INCLUDED
#include "ppc_context.h"
#include "wii/translated_bounds.h"
int main()
{
    if (PPC_IMAGE_BASE != 0x1000 || PPC_IMAGE_SIZE != 0x2000 ||
        PPC_CODE_BASE != 0x1100 || PPC_CODE_SIZE != 0x100)
        return 1;
    alignas(void*) uint8_t memory[0x4000]{};
    PPCFunc*& slot = PPC_LOOKUP_FUNC(memory, PPC_CODE_BASE + 4);
    return reinterpret_cast<uint8_t*>(&slot) != memory + 0x3008;
}
''')
        flags = ["clang++", "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-ffunction-sections", "-fdata-sections"]

        def run(command):
            result = subprocess.run([str(part) for part in command], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

        objects = []
        for index in range(2):
            obj = self.root / f"mapping-{index}.o"
            run(flags + ["-I" + str(translated), "-include", headers.ROOT / "consoles/wii/gather_pipe.h",
                         "-c", mapping, "-o", obj])
            objects.append(obj)
        runtime = self.root / "public.o"
        run(flags + ["-I" + str(headers.ROOT / "consoles"), "-I" + str(headers.ROOT / "runtime"), "-isystem", headers.ROOT / headers.XENON / "XenonUtils",
                     "-isystem", headers.ROOT / headers.XENON / "thirdparty/simde", "-c", public, "-o", runtime])
        program = self.root / "bounds-test"
        dead_strip = "-Wl,-dead_strip" if sys.platform == "darwin" else "-Wl,--gc-sections"
        run(["clang++", runtime, *objects, dead_strip, "-o", program])
        run([program])
        # A build with translated headers still uses its constants and needs no accessor definitions.
        run(flags + ["-I" + str(headers.ROOT / "consoles"), "-I" + str(headers.ROOT / "runtime"), "-isystem", headers.ROOT / headers.XENON / "XenonUtils",
                     "-isystem", headers.ROOT / headers.XENON / "thirdparty/simde",
                     "-include", translated / "ppc_config.h", public, dead_strip, "-o", program])
        run([program])


if __name__ == "__main__":
    unittest.main()
