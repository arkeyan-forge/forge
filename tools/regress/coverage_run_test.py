#!/usr/bin/env python3
"""Unit check for the finish and story routes of tools/regress/coverage_run.py and coverage_all.py: when a level counts
as played to its end, which entries --finish plays to their end, when the story counts as played through and when a
Heroic Challenge counts as played from the hub. Invented log lines, no game run.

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
LOADED = f"[level] level trigger 40001000 loaded: to {HUB}, completes, mode 0, level {L27}, asked {L27}\n"
FIRED = f"[level] level {L27} complete: trigger 40001000 fired, to {HUB} (ARKEYAN_LEVEL_COMPLETE)\n"
OPEN_27 = "open \\levels\\level_027\\mission.str -> 0x00000000\n"
OPEN_HUB = "open \\levels\\level_hub\\mission_stage2.str -> 0x00000000\n"


def ended(level):
    return f"[level] level {crc(coverage_run.camel(level))} complete: trigger 40001000 fired, to {HUB}\n"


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
    story = coverage_run.story_verdict
    whole = "".join(ended(level) for level in coverage_run.SSA_STORY + ["level_010b"]) + "open \\levels\\level_hub\\mission_stage6.str -> 0x00000000\n"
    checks += [
        ("the whole story", story(whole) == (True, "the story ended: 22 chapters and Kaos' arena, then level_hub (mission_stage6)")),
        ("part of it", story(ended("level_027") + ended("level_021"))
         == (False, "2 of 22 chapters ended (the last: level_021)")),
        ("nothing", story("") == (False, "0 of 22 chapters ended (the last: none)")),
        ("out of order", not story(ended("level_021") + ended("level_027"))[0]),
        ("no arena", not story(whole.replace(ended("level_010b"), ""))[0]),
    ]
    challenge = coverage_run.challenge_verdict
    chain = f"[level] level {HUB}: the story chain loads {crc('Challenge_Level_003')} (ARKEYAN_LEVEL_CHAIN)\n"
    opened = "open \\levels\\challenge_level_003\\mission.str -> 0x00000000\n"
    played = chain + opened + OPEN_HUB
    checks += [
        ("a challenge played and left, won", challenge(played, "challenge_level_003", 0x8) == (
            True, "challenge_level_003 started from the hub, then level_hub; figure: won (bits 00000008)")),
        ("not won", "figure: not won (bits 00000001)" in challenge(played, "challenge_level_003", 0x1)[1]),
        ("no figure", "figure: unknown" in challenge(played, "challenge_level_003", None)[1]),
        ("never left", challenge(chain + opened, "challenge_level_003", 0) == (
            False, "challenge_level_003 started from the hub, never left")),
        ("not from the hub", not challenge(opened + OPEN_HUB, "challenge_level_003", 0)[0]),
    ]
    bad = [name for name, good in checks if not good]
    for name, good in checks:
        print(("ok:   " if good else "FAIL: ") + name)
    print(f"coverage run test: {len(bad)} FAILED" if bad else "coverage run test: PASS")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
