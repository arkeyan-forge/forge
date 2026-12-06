#!/usr/bin/env python3
"""Check the coverage scripts' Windows side without a game: the .exe files are found, a stop asks the game to quit.

  python3 -I tools/regress/coverage_windows_test.py
"""
import importlib.util
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent


def load():
    spec = importlib.util.spec_from_file_location("coverage_run", HERE / "coverage_run.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class CoverageWindowsTest(unittest.TestCase):
    def test_exe_found(self):
        run = load()
        with tempfile.TemporaryDirectory() as base:
            run.ROOT = base
            folder = Path(base) / "build-giants" / "ArkeyanRuntime"
            folder.mkdir(parents=True)
            exe = folder / "Skylanders Giants.exe"
            exe.write_bytes(b"")
            exe.chmod(0o755)
            os.environ.pop("COVERAGE_EXE_GIANTS", None)
            self.assertEqual(run.exe_of("giants"), str(exe))

    def test_figure_tool_found(self):
        spec = importlib.util.spec_from_file_location("coverage_all", HERE / "coverage_all.py")
        coverage_all = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(coverage_all)
        with tempfile.TemporaryDirectory() as base:
            coverage_all.ROOT = base
            self.assertEqual(coverage_all.figure_test("giants"), "")  # not built: each figure entry says so
            folder = Path(base) / "build-giants" / "tests"
            folder.mkdir(parents=True)
            (folder / "ArkeyanFigureTest.exe").write_bytes(b"")
            self.assertEqual(coverage_all.figure_test("giants"), str(folder / "ArkeyanFigureTest.exe"))

    @unittest.skipUnless(os.name == "nt", "the quit line is the Windows stop")
    def test_stop_quits(self):
        run = load()
        with tempfile.TemporaryDirectory() as base:
            presses = Path(base) / "presses.txt"
            presses.write_text("")
            # A stand-in game that closes on the quit line, as the runtime does (host/input.h, PressFileQuit).
            wait = "import sys, time\nwhile 'quit' not in open(sys.argv[1]).read(): time.sleep(0.05)"
            stub = object.__new__(run.Run)
            stub.presses = str(presses)
            stub.proc = subprocess.Popen([sys.executable, "-I", "-c", wait, str(presses)])
            stub.stop()
            self.assertEqual(stub.proc.returncode, 0)  # quit by itself, not killed


if __name__ == "__main__":
    unittest.main()
