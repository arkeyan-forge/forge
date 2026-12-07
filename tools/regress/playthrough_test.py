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

    def test_waypoint(self):
        steps = load().parse("step a 10 x\n  to 1 -2.5 3 0.5\n")
        self.assertEqual(steps[0][3], [("to", 1.0, -2.5, 3.0, 0.5)])

    def test_portal_line(self):
        playthrough = load()
        self.assertEqual(len(playthrough.parse("portal new:112\nstep a 10 x\n  play\n")), 1)
        with self.assertRaises(ValueError):  # only before the first step
            playthrough.parse("step a 10 x\n  play\nportal new:112\n")

    def test_hero_last_position(self):
        hero = load().hero
        self.assertIsNone(hero("[level] x starts\n"))
        self.assertEqual(hero("[hero] 1.0 2.0 3.0\nother\n[hero] -4.5 0.0 6.25\n"), (-4.5, 0.0, 6.25))

    def test_choose_follows_learnt_moves(self):
        choose = load().choose
        # A camera turned a quarter: up moves +x, right moves -z.
        moves = {"lup": [1, 0, 0], "lright": [0, 0, -1], "ldown": [-1, 0, 0], "lleft": [0, 0, 1]}
        self.assertEqual(choose(moves, (0, 0, 0), (5, 0.3, 0)), ("lup",))
        self.assertEqual(choose(moves, (0, 0, 0), (0, 0, 5)), ("lleft",))
        self.assertEqual(choose(moves, (0, 0, 0), (-5, 0, -5)), ("lright", "ldown"))

    def test_bad_line(self):
        playthrough = load()
        for text in ("every 4 a\n", "step a 10\n", "step a 10 x\n  jump\n", "step a 10 x\n  to 1 2 3\n", ""):
            with self.assertRaises(ValueError):
                playthrough.parse(text)


if __name__ == "__main__":
    unittest.main()
