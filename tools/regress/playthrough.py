#!/usr/bin/env python3
"""One scripted playthrough: a new game played step by step in one continuous run, no level jump (ARKEYAN_LEVEL and
ARKEYAN_NEXT_LEVEL are never set). The run is isolated, headless and silent, as tools/regress/coverage_run.py's.

  playthrough.py <game> <disc> <run dir> [--route FILE]

The route (default tools/regress/routes/<game>.route) is a list of steps, after an optional "portal <figures>" line
(ARKEYAN_PORTAL_PLACE; coverage_run.py's figure by default):

  step <name> <timeout s> <regex>   the step ends when <regex> matches a log line written after it started
    every <period s> <press>        an ARKEYAN_PRESS line repeated from the step's start
    play                            the hero moves: A, the stick, the attacks, every 4 s
    to <x> <y> <z> <radius>         walk the hero there (the next "to" once within <radius>, the height aside),
                                    steered by the log's "[hero] x y z" lines (ARKEYAN_HERO_POSITION,
                                    engines/alchemy/hero_position.cpp)

Each step prints one row, also written to <run dir>/report.tsv: step, hint (ok, crash, hang, stuck), seconds since
launch, detail. The run stops at the first step that is not ok; the game's log stays in <run dir>.
"""
import math
import os
import re
import sys
import time

sys.dont_write_bytecode = True  # no __pycache__ in the tree
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import coverage_run  # noqa: E402


def parse(text):
    """The route's steps: (name, timeout, regex, actions); an action is ("every", period, press) or ("play",)."""
    steps = []
    for number, raw in enumerate(text.splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#") or (line.startswith("portal ") and not steps):
            continue
        words = line.split(None, 3)
        if words[0] == "step" and len(words) == 4:
            steps.append((words[1], float(words[2]), re.compile(words[3], re.M), []))
        elif words[0] == "every" and len(words) == 3 and steps:
            steps[-1][3].append(("every", float(words[1]), words[2]))
        elif words == ["play"] and steps:
            steps[-1][3].append(("play",))
        elif words[0] == "to" and len(line.split()) == 5 and steps:
            steps[-1][3].append(("to",) + tuple(float(v) for v in line.split()[1:]))
        else:
            raise ValueError(f"route line {number}: {raw.strip()}")
    if not steps:
        raise ValueError("the route has no step")
    return steps


HERO = re.compile(r"^\[hero\] (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)", re.M)
STICK = ("lup", "lright", "ldown", "lleft")


def hero(text):
    """The hero's last logged position, None before the first."""
    last = None
    for last in HERO.finditer(text, max(0, len(text) - 20000)):
        pass
    return tuple(float(v) for v in last.groups()) if last else None


def choose(moves, here, target):
    """The stick directions (one, or two side by side) whose learnt move points closest to the target."""
    want = [t - h for t, h in zip(target, here)]
    combos = [(d,) for d in moves] + [(a, b) for a, b in zip(STICK, STICK[1:] + STICK[:1]) if a in moves and b in moves]
    best, score = (), -2.0
    for combo in combos:
        move = [sum(moves[d][i] for d in combo) for i in range(3)]
        size = math.dist(move, (0, 0, 0)) * math.dist(want, (0, 0, 0))
        cos = sum(m * w for m, w in zip(move, want)) / size if size else -2.0
        if cos > score:
            best, score = combo, cos
    return best


def steer(driver, points, until, end):
    """Walks the hero through the points: each stick direction's move is learnt first (the camera decides it), then
    the best one is held for half a second at a time; a hero that does not get closer jumps, and after 4 s the moves
    are learnt again (the camera may have turned)."""
    run = driver.run

    def hold(presses, seconds):
        for press in presses:
            run.press(f"{press}:{seconds}" if press in STICK else press)
        stop = run.now() + seconds + 0.2
        while run.now() < stop:
            if not driver.step() or until(run.text):
                return False
            time.sleep(0.1)
        return True

    moves, best, stuck, index = {}, math.inf, 0, 0
    while run.now() < end and index < len(points):
        here = hero(run.text)
        if here is None:  # no hero yet (the level's opening scene): A moves its dialogs on
            if not hold(("a",), 1.0):
                return
            continue
        if len(moves) < len(STICK):  # learnt again when the hero stays stuck (the camera turned)
            d = next(d for d in STICK if d not in moves)
            if not hold((d,), 1.0):
                return
            move = [a - b for a, b in zip(hero(run.text), here)]
            moves[d] = move if math.dist(move, (0, 0, 0)) > 0.5 else None  # a wall, or a scene holding the hero
            continue
        learnt = {d: move for d, move in moves.items() if move}
        if len(learnt) < 2:  # held by a scene: A moves its dialogs on, then the moves are learnt again
            moves = {}
            if not hold(("a",), 1.0):
                return
            continue
        target, radius = points[index][:3], points[index][3]
        # The height does not count: the axis the stick moves least is the vertical one.
        up = min(range(3), key=lambda axis: sum(abs(move[axis]) for move in learnt.values()))
        flat = lambda point: [v for axis, v in enumerate(point) if axis != up]  # noqa: E731
        gap = math.dist(flat(here), flat(target))
        if gap <= radius:
            print(f"steer: reached {' '.join(f'{v:g}' for v in target)} at {run.now():.0f} s", flush=True)
            index, best, stuck = index + 1, math.inf, 0
            continue
        stuck = stuck + 1 if gap > best - radius * 0.1 else 0
        best = min(best, gap)
        if stuck >= 8:
            moves, best, stuck = {}, math.inf, 0
            continue
        if not hold(choose(learnt, here, target) + (("a",) if stuck else ()), 0.5):
            return


def main():
    args = sys.argv[1:]
    if len(args) < 3:
        print(__doc__.strip().split("\n\n")[1], file=sys.stderr)
        sys.exit(2)
    game, iso, rundir = args[:3]
    route = os.path.join(os.path.dirname(os.path.abspath(__file__)), "routes", game + ".route")
    if args[3:5] and args[3] == "--route":
        route = args[4]
    with open(route) as f:
        text = f.read()
    steps = parse(text)
    portal = re.search(r"^portal (\S+)", text, re.M)
    os.makedirs(rundir, exist_ok=True)
    run = coverage_run.Run(game, iso, rundir, "playthrough", "", False, "")
    driver = coverage_run.Driver(run)
    rows = []
    run.launch({"ARKEYAN_HERO_POSITION": "1", **({"ARKEYAN_PORTAL_PLACE": portal.group(1)} if portal else {})})
    try:
        for name, timeout, proof, actions in steps:
            begin, mark = run.now(), len(run.text)
            points = [action[1:] for action in actions if action[0] == "to"]
            for action in actions:
                if action[0] == "to":
                    continue
                if action[0] == "play":
                    driver.play(begin + 1, timeout)
                else:
                    t = begin + action[1]
                    while t < begin + timeout:
                        driver.at(t, action[2])
                        t += action[1]
            # shortcut: when the log tail is trimmed (over 4 MB) the whole kept text is searched again.
            found = lambda text: proof.search(text, mark if len(text) >= mark else 0) is not None
            if points:
                steer(driver, points, found, begin + timeout)
            done = driver.wait(max(0.0, begin + timeout - run.now()), found)
            driver.queue = []
            hint, detail = coverage_run.describe(driver, run.now() if done else -1, run)
            if hint == "not_reached":
                hint, detail = "stuck", f"no '{proof.pattern}' in {timeout:.0f} s; " + detail.split("; ", 1)[-1]
            rows.append((name, hint, f"{run.now():.0f}", detail))
            print("\t".join(rows[-1]), flush=True)
            if hint != "ok":
                break
    finally:
        run.stop()
        with open(os.path.join(rundir, "report.tsv"), "w") as f:
            f.writelines("\t".join(row) + "\n" for row in rows)
    sys.exit(0 if len(rows) == len(steps) and all(row[1] == "ok" for row in rows) else 1)


if __name__ == "__main__":
    main()
