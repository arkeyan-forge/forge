"""tools/rename_arkeyan.py on an invented checkout. Run: python3 -I tools/rename_arkeyan_test.py"""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

SCRIPT = Path(__file__).resolve().with_name("rename_arkeyan.py")

BEFORE = {
    "runtime/host/run.cpp": 'skyenv::Get("SKY_LEVEL"); skyenv::Get("SKY_LAUNCHER_INI");\n'
                            'const std::string player = "SKY_PLAYER_" + std::to_string(n);\n'
                            'skyenv::Get("SKYLANDERS_DATA"); skyenv::Get("SKY_NETPLAY_TRACE");\n'
                            'skyenv::Get("SKY_NETPLAY_TRACE_FRAMES"); skyenv::Get("SKYLAUNCHER_ENVTEST_NAV");\n'
                            'MY_SKY_LEVEL SKY_Level sky_add_tests SKYLAUNCHER_VERSION\n',
    "runtime/host/env_file_test.cpp": 'file << "# aids\\nSKY_EMPTY=\\n";\n',
    "tools/run.sh": 'export SKY_LOG=$R/log SKY_PRESS="${SKY_PRESS-start:1}"\n'
                    'game=${ARKEYAN_GAME:-${SKY_GAME:-${SSA_GAME:-ssa}}}\n'
                    'cmake -DSKY_TESTS_ONLY=ON -DSSA_WERROR=ON\n',
    "runtime/host/env_test.cpp": 'Check(Get("SKY_LAUNCHER_X"), "SKYLAUNCHER_X");\n',
    "common/host/env.h": 'namespace skyenv { "ARKEYAN_X" then "SKY_X", then "SSA_X" }\n',
    "games/spyros-adventure/ssa/docs/history.md": "Run with SKY_LEVEL=level_027.\n",
}

AFTER = {
    "runtime/host/run.cpp": 'arkeyanenv::Get("ARKEYAN_LEVEL"); arkeyanenv::Get("ARKEYAN_LAUNCHER_INI");\n'
                            'const std::string player = "ARKEYAN_PLAYER_" + std::to_string(n);\n'
                            'arkeyanenv::Get("ARKEYAN_DATA"); arkeyanenv::Get("ARKEYAN_NETPLAY_TRACE_FILE");\n'
                            'arkeyanenv::Get("ARKEYAN_NETPLAY_TRACE_FRAMES"); arkeyanenv::Get("ARKEYAN_LAUNCHER_ENVTEST_NAV");\n'
                            'MY_SKY_LEVEL SKY_Level arkeyan_add_tests SKYLAUNCHER_VERSION\n',
    "runtime/host/env_file_test.cpp": 'file << "# aids\\nARKEYAN_EMPTY=\\n";\n',
    "tools/run.sh": 'export ARKEYAN_LOG=$R/log ARKEYAN_PRESS="${ARKEYAN_PRESS-start:1}"\n'
                    'game=${ARKEYAN_GAME:-${SKY_GAME:-${SSA_GAME:-ssa}}}\n'
                    'cmake -DARKEYAN_TESTS_ONLY=ON -DARKEYAN_WERROR=ON\n',
    # A line about the older spellings keeps them.
    "runtime/host/env_test.cpp": BEFORE["runtime/host/env_test.cpp"],
    "common/host/env.h": 'namespace arkeyanenv { "ARKEYAN_X" then "SKY_X", then "SSA_X" }\n',
    "games/spyros-adventure/ssa/docs/history.md": BEFORE["games/spyros-adventure/ssa/docs/history.md"],
}


class RenameArkeyan(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        subprocess.run(["git", "init", "-q"], cwd=self.root, check=True)
        for path, text in BEFORE.items():
            (self.root / path).parent.mkdir(parents=True, exist_ok=True)
            (self.root / path).write_text(text)
            subprocess.run(["git", "add", path], cwd=self.root, check=True)

    def run_tool(self, *args):
        return subprocess.run([sys.executable, "-I", str(SCRIPT), *args, str(self.root)], capture_output=True,
                              text=True)

    def test_sky_names_become_arkeyan(self):
        self.assertEqual(self.run_tool().returncode, 0)
        for path, text in AFTER.items():
            self.assertEqual((self.root / path).read_text(), text, path)

    def test_second_run_changes_nothing(self):
        self.run_tool()
        self.assertIn("0 files rewritten", self.run_tool().stdout)

    def test_check_lists_sky_names(self):
        result = self.run_tool("--check")
        self.assertEqual(result.returncode, 1)
        self.assertIn("SKY_LEVEL", result.stdout)
        self.assertIn("skyenv", result.stdout)
        self.run_tool()
        self.assertEqual(self.run_tool("--check").returncode, 0, self.run_tool("--check").stdout)


if __name__ == "__main__":
    unittest.main()
