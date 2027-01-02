"""tools/ci/game_versions.py on an invented repository. Run: python3 -I tools/ci/game_versions_test.py"""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

SCRIPT = Path(__file__).resolve().with_name("game_versions.py")
GAMES = ("ssa", "giants", "swapforce", "trapteam", "superchargers", "imaginators", "racing", "battlegrounds",
         "lostislands", "cloudpatrol", "superchargers_wiiu", "ssa_wiiu", "imaginators_wiiu", "swapforce_wiiu",
         "trapteam_wiiu", "ssa_3ds", "giants_3ds", "swapforce_3ds", "trapteam_3ds", "racing_3ds")

FOLDER = {"ssa": "spyros-adventure", "ssa_3ds": "spyros-adventure", "swapforce": "swap-force"}


class GameVersions(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.git("init", "-q")
        for game in GAMES:
            self.write(f"games/{FOLDER.get(game, game)}/{game}/game.txt", f"id={game}\nversion=0.1.0\n")
        self.write("runtime/render.cpp", "a\n")
        self.commit("v1.0.0")

    def git(self, *arguments, at=None):
        subprocess.run(["git", "-c", "user.name=test", "-c", "user.email=test@invalid", *arguments], cwd=at or self.root,
                       check=True, capture_output=True)

    def write(self, path, text):
        (self.root / path).parent.mkdir(parents=True, exist_ok=True)
        (self.root / path).write_text(text)

    def commit(self, tag=None):
        self.git("add", "-A")
        self.git("commit", "-q", "-m", "change")
        if tag:
            self.git("tag", tag)

    def bump(self, *games):
        for game in games:
            self.write(f"games/{FOLDER.get(game, game)}/{game}/game.txt", f"id={game}\nversion=0.1.1\n")

    def run_check(self):
        result = subprocess.run([sys.executable, "-I", str(SCRIPT)], cwd=self.root, capture_output=True, text=True)
        return result.returncode, result.stderr

    def test_runtime_change_without_bump_fails_for_every_game(self):
        self.write("runtime/render.cpp", "b\n")
        self.bump("trapteam")
        self.commit("v1.0.1")
        code, errors = self.run_check()
        self.assertEqual(code, 1)
        for game in set(GAMES) - {"trapteam"}:
            self.assertIn(f"{game}: 1 file(s) changed since v1.0.0", errors)
        self.assertNotIn("trapteam:", errors)

    def test_change_with_bump_passes(self):
        self.write("runtime/render.cpp", "b\n")
        self.bump(*GAMES)
        self.commit()
        self.assertEqual(self.run_check(), (0, ""))

    def test_one_game_and_its_engine_only(self):
        self.write("games/swap-force/swapforce/fix.cpp", "b\n")
        self.write("games/spyros-adventure/lux/hook.cpp", "b\n")
        self.commit()
        code, errors = self.run_check()
        self.assertEqual(code, 1)
        self.assertIn("swapforce:", errors)
        self.assertIn("ssa:", errors)
        self.assertNotIn("giants", errors)
        self.assertNotIn("racing", errors)

    def test_the_wiiu_editions_share_their_engine(self):
        self.write("engines/alchemy/wiiu/engine.cpp", "b\n")
        self.commit()
        code, errors = self.run_check()
        self.assertEqual(code, 1)
        self.assertIn("ssa_wiiu:", errors)
        self.assertIn("superchargers_wiiu:", errors)
        self.assertIn("imaginators_wiiu:", errors)
        self.assertIn("trapteam_wiiu:", errors)
        self.assertNotIn("giants:", errors)

    def test_the_arm_translator_reaches_the_android_and_3ds_games_alone(self):
        self.write("tools/recompilers/armrecomp/arm_translate.cpp", "b\n")
        self.bump("battlegrounds", "lostislands", "cloudpatrol", "ssa_3ds", "giants_3ds", "swapforce_3ds",
                  "trapteam_3ds")
        self.commit()
        code, errors = self.run_check()
        self.assertEqual(code, 1)
        self.assertEqual(errors.count("error:"), 1)
        self.assertIn("racing_3ds:", errors)

    def test_a_3ds_edition_follows_its_folder_and_the_runtime(self):
        self.write("games/spyros-adventure/ssa_3ds/adapter.cpp", "b\n")
        self.write("consoles/wii/gx.cpp", "b\n")
        self.commit()
        errors = self.run_check()[1]
        self.assertIn("ssa_3ds:", errors)
        self.assertNotIn("giants_3ds:", errors)

    def test_racing_has_no_engine_but_follows_the_runtime(self):
        self.write("engines/alchemy/hook.cpp", "b\n")
        self.bump(*(set(GAMES) - {"racing"}))
        self.commit()
        self.assertEqual(self.run_check()[0], 0)
        self.write("runtime/render.cpp", "b\n")
        self.commit()
        code, errors = self.run_check()
        self.assertEqual(code, 1)
        self.assertIn("racing:", errors)

    def test_a_game_new_since_the_release_needs_no_bump(self):
        self.git("rm", "-q", "-r", "games/racing/racing")
        self.commit("v1.0.1")
        self.write("games/racing/racing/game.txt", "id=racing\nversion=0.1.0\n")
        self.write("runtime/render.cpp", "b\n")
        self.bump(*(set(GAMES) - {"racing"}))
        self.commit()
        self.assertEqual(self.run_check(), (0, ""))

    def test_lost_islands_follows_the_library_it_shares(self):
        self.write("consoles/mobile/bedrock.cpp", "b\n")
        self.bump("battlegrounds")
        self.commit()
        code, errors = self.run_check()
        self.assertEqual(code, 1)
        self.assertIn("lostislands:", errors)
        self.assertNotIn("racing", errors)

    def test_a_console_reaches_its_own_games(self):
        self.write("consoles/3ds/pica.cpp", "b\n")
        self.bump("ssa_3ds", "giants_3ds", "swapforce_3ds", "trapteam_3ds", "racing_3ds")
        self.commit()
        self.assertEqual(self.run_check(), (0, ""))

    def test_the_xbox_360_reaches_its_own_games(self):
        self.write("consoles/xbox360/kernel/xam.cpp", "b\n")
        self.bump("ssa", "giants", "swapforce", "trapteam", "superchargers", "imaginators")
        self.commit()
        self.assertEqual(self.run_check(), (0, ""))

    def test_a_game_in_its_own_repository(self):
        folder = self.root / "games/giants"
        self.git("rm", "-q", "-r", "games/giants")
        self.write("games/giants/giants/game.txt", "id=giants\nversion=0.1.0\n")
        self.git("init", "-q", at=folder)
        self.git("add", "-A", at=folder)
        self.git("commit", "-q", "-m", "first", at=folder)
        self.write(".gitmodules", '[submodule "giants"]\n\tpath = games/giants\n\turl = ../giants.git\n')
        self.commit("v1.0.1")
        self.assertEqual(self.run_check(), (0, ""))  # the same files, from another repository: nothing to bump
        self.write("games/giants/giants/fix.cpp", "b\n")
        self.git("add", "-A", at=folder)
        self.git("commit", "-q", "-m", "fix", at=folder)
        self.commit()
        code, errors = self.run_check()
        self.assertEqual((code, errors.count("error:")), (1, 1))
        self.assertIn("giants: 1 file(s) changed since v1.0.1 (first: games/giants/giants/fix.cpp)", errors)

    def test_docs_tests_and_dev_tools_need_no_bump(self):
        for path in ("docs/a.md", "README.md", "runtime/render_test.cpp", "tools/ci/run.sh", "tools/regress/a.sh"):
            self.write(path, "b\n")
        self.commit()
        self.assertEqual(self.run_check()[0], 0)

    def test_builder_change_needs_a_bump(self):
        self.write("tools/arkeyan-builder/main.cpp", "b\n")
        self.commit()
        self.assertEqual(self.run_check()[0], 1)

    def test_lower_version_fails(self):
        self.write("games/giants/giants/game.txt", "id=giants\nversion=0.0.9\n")
        self.commit()
        code, errors = self.run_check()
        self.assertEqual(code, 1)
        self.assertIn("giants: version 0.0.9 is lower than 0.1.0", errors)

    def test_tag_on_head_is_not_its_own_base(self):
        self.write("runtime/render.cpp", "b\n")
        self.commit("v1.0.1")
        self.git("tag", "v1.0.1-again")
        code, errors = self.run_check()
        self.assertEqual(code, 1)
        self.assertIn("since v1.0.0", errors)


if __name__ == "__main__":
    unittest.main()
