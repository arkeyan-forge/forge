#!/usr/bin/env python3
"""Check the playthrough routes without a game: every route parses, a bad line is refused.

  python3 -I tools/regress/playthrough_test.py
"""
import importlib.util
from pathlib import Path
import unittest

HERE = Path(__file__).resolve().parent


def load():
    spec = importlib.util.spec_from_file_location("playthrough", HERE / "playthrough.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class PlaythroughTest(unittest.TestCase):
    def test_routes_parse(self):
        playthrough = load()
        for route in sorted((HERE / "routes").glob("*.route")):
            steps = playthrough.parse(route.read_text())
            self.assertTrue(all(actions for _, _, _, actions in steps), route.name)

    def test_step_fields(self):
        steps = load().parse("# a comment\nstep a 10 ^\[level\] x starts\n  every 4 a\n  play\n")
        name, timeout, proof, actions = steps[0]
        self.assertEqual((name, timeout, actions), ("a", 10.0, [("every", 4.0, "a"), ("play",)]))
        self.assertTrue(proof.search("log\n[level] x starts\n"))

    def test_bad_line(self):
        playthrough = load()
        for text in ("every 4 a\n", "step a 10\n", "step a 10 x\n  jump\n", ""):
            with self.assertRaises(ValueError):
                playthrough.parse(text)


if __name__ == "__main__":
    unittest.main()
