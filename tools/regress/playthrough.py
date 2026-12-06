#!/usr/bin/env python3
"""One scripted playthrough: a new game played step by step in one continuous run, no level jump (ARKEYAN_LEVEL and
ARKEYAN_NEXT_LEVEL are never set). The run is isolated, headless and silent, as tools/regress/coverage_run.py's.

  playthrough.py <game> <disc> <run dir> [--route FILE]

The route (default tools/regress/routes/<game>.route) is a list of steps:

  step <name> <timeout s> <regex>   the step ends when <regex> matches a log line written after it started
    every <period s> <press>        an ARKEYAN_PRESS line repeated from the step's start
    play                            the hero moves: A, the stick, the attacks, every 4 s

Each step prints one row, also written to <run dir>/report.tsv: step, hint (ok, crash, hang, stuck), seconds since
launch, detail. The run stops at the first step that is not ok; the game's log stays in <run dir>.
"""
import os
import re
import sys

sys.dont_write_bytecode = True  # no __pycache__ in the tree
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import coverage_run  # noqa: E402


def parse(text):
    """The route's steps: (name, timeout, regex, actions); an action is ("every", period, press) or ("play",)."""
    steps = []
    for number, raw in enumerate(text.splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        words = line.split(None, 3)
        if words[0] == "step" and len(words) == 4:
            steps.append((words[1], float(words[2]), re.compile(words[3], re.M), []))
        elif words[0] == "every" and len(words) == 3 and steps:
            steps[-1][3].append(("every", float(words[1]), words[2]))
        elif words == ["play"] and steps:
            steps[-1][3].append(("play",))
        else:
            raise ValueError(f"route line {number}: {raw.strip()}")
    if not steps:
        raise ValueError("the route has no step")
    return steps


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
        steps = parse(f.read())
    os.makedirs(rundir, exist_ok=True)
    run = coverage_run.Run(game, iso, rundir, "playthrough", "", False, "")
    driver = coverage_run.Driver(run)
    rows = []
    run.launch({})
    try:
        for name, timeout, proof, actions in steps:
            begin, mark = run.now(), len(run.text)
            for action in actions:
                if action[0] == "play":
                    driver.play(begin + 1, timeout)
                else:
                    t = begin + action[1]
                    while t < begin + timeout:
                        driver.at(t, action[2])
                        t += action[1]
            # shortcut: when the log tail is trimmed (over 4 MB) the whole kept text is searched again.
            found = lambda text: proof.search(text, mark if len(text) >= mark else 0) is not None
            done = driver.wait(timeout, found)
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
