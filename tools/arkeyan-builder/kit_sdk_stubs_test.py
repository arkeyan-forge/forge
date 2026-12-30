"""The macOS kit's SDK stubs from the tools' own output formats; nothing is linked."""
import importlib.util
import pathlib
import unittest

SCRIPT = pathlib.Path(__file__).with_name("kit_sdk_stubs.py")
spec = importlib.util.spec_from_file_location("kit_sdk_stubs", SCRIPT)
stubs = importlib.util.module_from_spec(spec)
spec.loader.exec_module(stubs)

OTOOL = """game:
\t/System/Library/Frameworks/Metal.framework/Versions/A/Metal (compatibility version 1.0.0, current version 1.0.0)
\t/System/Library/Frameworks/CoreHaptics.framework/Versions/A/CoreHaptics (compatibility version 1.0.0, current version 1.0.0, weak)
\t/usr/lib/libobjc.A.dylib (compatibility version 1.0.0, current version 228.0.0)
\t/usr/lib/libc++.1.dylib (compatibility version 1.0.0, current version 2000.0.0)
"""
IMPORTS = """game [arm64]:
    -imports:
      _MTLCreateSystemDefaultDevice  (from Metal)
      _OBJC_CLASS_$_CHHapticEngine [weak-import] (from CoreHaptics)
      0x0002  _objc_msgSend  (from libobjc)
      __ZTISt9exception  (from libc++)
      _game_code  (from <flat-namespace>)
"""


class KitSdkStubsTest(unittest.TestCase):
    def test_apple_link(self):
        args = ["${CXX}", "c++", "-target", "aarch64-macos.26.0", "-g0", "-F${KIT}/sdk/Frameworks", "-L${KIT}/sdk/lib",
                "${KIT}/lib/a.a", "-o", "${OUT}", "${OBJECTS}", "-framework", "Metal"]
        self.assertEqual(stubs.apple_link(args, "/kit", "/out"),
                         ["/usr/bin/clang++", "-arch", "arm64", "-mmacosx-version-min=26.0",
                          "-Wl,-undefined,dynamic_lookup", "-g0", "/kit/lib/a.a", "-o", "/out", "-framework", "Metal"])

    def test_tables(self):
        paths = stubs.libraries(OTOOL)
        self.assertEqual(paths["libobjc"], "/usr/lib/libobjc.A.dylib")
        self.assertEqual(paths["Metal"], "/System/Library/Frameworks/Metal.framework/Versions/A/Metal")
        table = stubs.imports(IMPORTS)
        self.assertIn(("CoreHaptics", "_OBJC_CLASS_$_CHHapticEngine"), table)
        self.assertIn(("libobjc", "_objc_msgSend"), table)
        self.assertEqual(len(table), 5)
        # What the linker added by itself is named; what the recipe names already, weak or not, stays as it is.
        args = ["-framework", "Metal", "-Xlinker", "-weak_framework", "-Xlinker", "CoreHaptics", "-lc++"]
        self.assertEqual(stubs.linked(args, paths), args + ["-lobjc"])
        self.assertEqual(stubs.linked([], {"IOKit": paths["Metal"]}), ["-framework", "IOKit"])

    def test_stub(self):
        self.assertEqual(stubs.stub("/usr/lib/libobjc.A.dylib", {"_b", "_a"}),
                         "--- !tapi-tbd\ntbd-version: 4\ntargets: [ arm64-macos ]\n"
                         "install-name: '/usr/lib/libobjc.A.dylib'\nexports:\n  - targets: [ arm64-macos ]\n"
                         "    symbols: [ '_a', '_b' ]\n...\n")
        self.assertNotIn("exports", stubs.stub("/usr/lib/libz.1.dylib", ()))


if __name__ == "__main__":
    unittest.main()
