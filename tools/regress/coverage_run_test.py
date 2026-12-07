#!/usr/bin/env python3
"""Unit check for the finish route of tools/regress/coverage_run.py and coverage_all.py: when a level counts as played
to its end, and which entries --finish plays to their end. Invented log lines, no game run.

  tools/regress/coverage_run_test.py

Exit code 0: pass.
"""
import os
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import coverage_all  # noqa: E402
import coverage_run  # noqa: E402


def crc(name):
    return f"{zlib.crc32(name.encode()):08X}"


L27, HUB = crc("Level_027"), crc("Level_Hub")
LOADED = f"[level] level trigger 40001000 loaded: to {HUB}, completes, level {L27}, asked {L27}\n"
FIRED = f"[level] level {L27} complete: trigger 40001000 fired, to {HUB} (ARKEYAN_LEVEL_COMPLETE)\n"
OPEN_27 = "open \\levels\\level_027\\mission.str -> 0x00000000\n"
OPEN_HUB = "open \\levels\\level_hub\\mission_stage2.str -> 0x00000000\n"


def main():
    finished = coverage_run.finished
    checks = [
        ("finished", finished(OPEN_27 + LOADED + FIRED + OPEN_HUB, "level_027")
         == (True, "finished: the level's end fired, then level_hub loaded")),
        ("the next level loaded before the end does not count", not finished(OPEN_HUB + LOADED + FIRED, "level_027")[0]),
        ("the same level loaded again does not count", not finished(LOADED + FIRED + OPEN_27, "level_027")[0]),
        ("no trigger", finished(OPEN_27, "level_027")
         == (False, "not finished: no trigger that completes the level was loaded")),
        ("never fired", "never fired" in finished(OPEN_27 + LOADED, "level_027")[1]),
        ("unloaded", "unloaded" in finished(
            LOADED + "[level] level trigger 40001000 is gone, level 2F2FA0CC not completed\n", "level_027")[1]),
        ("another level", "another level" in finished(LOADED + FIRED + OPEN_HUB, "level_021")[1]),
        ("level names hash as the game's", crc(coverage_run.camel("level_010b")) == "AE44665C"),
    ]
    game = coverage_all.Game.__new__(coverage_all.Game)
    game.game, game.finish = "ssa", True
    story = {"area": "story", "route": "hero"}
    checks += [
        ("--finish plays a story level to its end", game.route(story) == "finish"),
        ("and an adventure pack", game.route({"area": "adventure packs", "route": "hero"}) == "finish"),
        ("not the hub", game.route({"area": "hub", "route": "hero"}) == "hero"),
        ("not a challenge", game.route({"area": "heroic challenges", "route": "hero"}) == "hero"),
    ]
    game.finish = False
    checks.append(("without --finish, as before", game.route(story) == "hero"))
    game.game, game.finish = "giants", True
    checks.append(("a game without a level-end hook, as before", game.route({"area": "story", "route": "level"})
                   == "level"))
    bad = [name for name, good in checks if not good]
    for name, good in checks:
        print(("ok:   " if good else "FAIL: ") + name)
    print(f"coverage run test: {len(bad)} FAILED" if bad else "coverage run test: PASS")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
