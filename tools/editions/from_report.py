"""Turn a player's edition report (the file of the launcher's "Ask for this version", or Arkeyan-Builder --edition-report)
into a release entry.

usage: python3 -I tools/editions/from_report.py <report.txt> [--ours <our disc's file>] [--write]
       python3 -I tools/editions/from_report.py --self-test

Prints the release entry for games/*/<id>/info.cpp and for the launcher's src/launcher/launcher_games.cpp, and the
game.txt lists with the new hashes appended (docs/tools/edition_finder.md). A header-only edition (the report's result is
"supported, the same game code as ...") is already accepted by every check: its entry only names it. A disc of other
code also has an "Addresses on this disc" section: --write then makes games/*/<id>/editions/<media ID>/addresses.h, the
game's addresses.h with this disc's addresses ("sure", "call graph", "likely"; a "likely" one is marked to check) and
every address not found commented out, for a build of that edition (-DARKEYAN_EDITION=<media ID>). The report holds ids
and hashes only; nothing here reads a disc.

The launcher's file also maps the disc's functions. --ours compares it with the map of a supported disc (`Arkeyan Launcher
--edition-file <disc>`, kept in private/): the same functions at the same places need the release entry only; otherwise
each address of addresses.h is looked for on the player's disc, for --write.

A Wii U game's file is another one: its executables, each with a CRC-32 of every name it holds. The port's hooks go by name,
so it prints the hooks each lacks (games/*/<id>/hooks.txt) and the entries that say the version was tried.
"""
import bisect
import collections
import glob
import os
import re
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def folder(game):
    return glob.glob(f"{ROOT}/games/*/{game}")[0]
AREAS = ((0x000000FF, "North America"), (0x0000FF00, "Japan and Asia"), (0x00FF0000, "Europe and Australia"))


def parse(text):
    report = {"addresses": {}, "missing": []}
    section = None
    for line in text.splitlines():
        line = line.strip().strip("`")
        if line.startswith("Addresses on this disc:"):
            section = "addresses"
        elif line == "Not found:":
            section = "missing"
        elif line.startswith("- ") and section == "addresses":
            name, ours, theirs, confidence = line[2:].split(" ", 3)
            report["addresses"][name] = (int(ours, 16), int(theirs, 16), confidence)
        elif line.startswith("- ") and section == "missing":
            report["missing"].append(line[2:].split(" ", 1)[0])
        elif ": " in line and not line.startswith("- "):
            key, value = line.split(": ", 1)
            report[key] = value
    match = re.match(r"(.*) \((\w+)\)$", report.get("Game", ""))
    if not match:
        raise SystemExit("error: the report names no game of the kit (its Game: line)")
    report["name"], report["id"] = match.groups()
    report["xex"] = re.search(r"SHA-256 ([0-9a-f]{64})", report["default.xex"]).group(1)
    image = re.search(r"SHA-256 ([0-9a-f]{64})", report.get("Loaded image", ""))
    if not image:
        raise SystemExit("error: the report has no loaded image hash (its executable could not be decrypted)")
    report["image"] = image.group(1)
    a, b, c, d = (int(part) for part in report["Version"].split("."))
    report["version"] = a << 28 | b << 24 | c << 8 | d
    region = re.match(r"([0-9A-F]{8})", report.get("Region", ""))
    report["label"] = label(int(region.group(1), 16) if region else None)
    return report


Function = collections.namedtuple("Function", "words hash calls data tables")


def read_map(text):
    """{address: Function} of a launcher's file; empty without a map."""
    functions = {}
    for line in text.partition("\nCode: ")[2].splitlines()[1:]:
        start, words, code, calls, data, tables = line.split(" ")
        numbers = [[] if field == "-" else [int(item, 16) for item in field.split(",")] for field in (calls, data)]
        functions[int(start, 16)] = Function(int(words), code, *numbers, tables)
    return functions


def match(ours, theirs):
    """{our function: (theirs, how sure)}. The code only one function has on each side, then what matched functions call,
    then their neighbours; last, a function whose code changed, found by who calls it."""
    def places(functions):
        found = collections.defaultdict(list)
        for start, function in functions.items():
            found[function.words, function.hash].append(start)
        return found

    if [(start, f.words) for start, f in ours.items()] == [(start, f.words) for start, f in theirs.items()]:
        return {start: (start, "sure" if f.hash == theirs[start].hash else "its code changed") for start, f in ours.items()}
    pairs, taken, queue, changed = {}, set(), collections.deque(), {}

    def pair(a, b, confidence):
        if a in ours and b in theirs and a not in pairs and b not in taken:
            if ours[a][:2] == theirs[b][:2]:
                pairs[a] = b, confidence
                taken.add(b)
                queue.append((a, b))
            elif confidence == "call graph":
                changed.setdefault(a, collections.Counter())[b] += 1

    known = places(theirs)
    for code, starts in places(ours).items():
        if len(starts) == 1 and len(known[code]) == 1:
            pair(starts[0], known[code][0], "sure")
    lists = list(ours), list(theirs)
    at = [{start: i for i, start in enumerate(starts)} for starts in lists]
    neighbours = collections.deque()
    while queue or neighbours:
        if queue:
            a, b = queue.popleft()
            for ours_called, theirs_called in zip(ours[a].calls, theirs[b].calls):
                pair(ours_called, theirs_called, "call graph")
            neighbours.append((a, b))
            continue
        a, b = neighbours.popleft()
        for step in (-1, 1):
            i, j = at[0][a] + step, at[1][b] + step
            if 0 <= i < len(lists[0]) and 0 <= j < len(lists[1]):
                pair(lists[0][i], lists[1][j], "likely")
    for a, votes in changed.items():
        b = votes.most_common(1)[0][0]
        if a not in pairs and b not in taken:
            pairs[a] = b, "its code changed"
            taken.add(b)
    return pairs


def find_addresses(names, ours, theirs):
    """The report's "addresses" and "missing" for {name: our address}, a function's, one inside it or a data address."""
    pairs = match(ours, theirs)
    data = collections.defaultdict(collections.Counter)
    for a, (b, confidence) in pairs.items():
        if confidence != "its code changed":
            for mine, their in zip(ours[a].data, theirs[b].data):
                data[mine][their] += 1
    starts = sorted(ours)
    found, missing = {}, []
    for name, address in names.items():
        start = starts[max(bisect.bisect_right(starts, address) - 1, 0)]
        inside = 0 <= address - start < ours[start].words * 4
        if inside and start in pairs and (address == start or pairs[start][1] != "its code changed"):
            found[name] = address, pairs[start][0] + address - start, pairs[start][1]
        elif not inside and data[address]:
            (theirs_at, votes), *others = data[address].most_common(2)
            found[name] = address, theirs_at, "sure" if not others else f"likely: {votes} of {data[address].total()} uses"
        else:
            missing.append(name)
    return found, missing


def named_addresses(header):
    """{name: address} of an addresses.h."""
    names = {name: int(address, 16)
             for name, address in re.findall(r"#define\s+(GAME_HOOK_\w+)\s+(?:\\\s*)?sub_([0-9A-F]{8})", header)}
    names.update((name, int(address, 16)) for name, address in re.findall(r"\b(\w+)\s*=\s*0x(8[0-9A-Fa-f]{7})\b", header))
    return names


def label(region):
    if region is None:
        return "Other region"
    if region == 0xFFFFFFFF:
        return "Region free"
    names = [name for mask, name in AREAS if region & mask]
    return ", ".join(names) or "Other region"


def entries(report):
    same = re.match(r"supported, the same game code as (.*) \(only", report.get("Result", ""))
    note = ("the same functions at the same addresses" if report.get("same")
            else f"the same loaded image as {same.group(1)}: only the XEX header differs" if same
            else "another game code: its addresses in editions/%s/addresses.h" % report["Media ID"])
    release = '{ "%s", 0x%s, 0x%s, 0x%08X,\n            "%s",\n            "%s" },' % (
        report["label"], report["Title ID"], report["Media ID"], report["version"], report["xex"], report["image"])
    return (f"// games/{report['id']}/info.cpp and src/launcher/launcher_games.cpp (the {report['name']} releases):\n"
            f"        // {report['label']} edition, from a player's report ({note}).\n        {release}\n"
            f"// games/{report['id']}/game.txt: append to each list\n"
            f"xex_sha256=...,{report['xex']}\nimage_sha256=...,{report['image']}\nreleases=...;{report['label']}\n")


def edition_header(header, report):
    """The game's addresses.h with this disc's addresses."""
    found, missing = report["addresses"], set(report["missing"])
    out = [f"// {report['name']}, {report['label']} edition (media ID {report['Media ID']}): games/{report['id']}/"
           "addresses.h with this disc's addresses, made by tools/editions/from_report.py from its edition report.\n"
           "// Every address below was found by its fingerprint (docs/tools/edition_finder.md); \"check\" marks a likely one.\n"]
    lines = header.splitlines(keepends=True)
    i = 0
    while i < len(lines):
        # A definition with its continued lines.
        block = lines[i]
        while block.rstrip("\n").endswith("\\") and i + 1 < len(lines):
            i += 1
            block += lines[i]
        i += 1
        hook = re.search(r"#define\s+(GAME_HOOK_\w+)\s+(?:\\\s*)?sub_([0-9A-F]{8})", block)
        names = [hook.group(1)] if hook else re.findall(r"(\w+)\s*=\s*0x[0-9A-Fa-f]{8}\b", block) if "constexpr" in block else []
        for name in names:
            if name in found:
                ours, theirs, confidence = found[name]
                block = block.replace("%08X" % ours, "%08X" % theirs).replace("%08x" % ours, "%08X" % theirs)
                if confidence not in ("sure", "call graph"):
                    block = block.rstrip("\n") + f" // check: {confidence}\n"
            elif name in missing:
                block = "".join("// NOT FOUND on this edition: " + part for part in block.splitlines(keepends=True))
        out.append(block)
    return "".join(out)


def compare(report, ours, theirs, header):
    """What supporting the disc takes, from both maps."""
    if not ours or not theirs:
        raise SystemExit("error: no map of the disc's functions (its executable could not be read, or an old report)")
    moved = [start for start in ours if start not in theirs or ours[start].words != theirs[start].words]
    changed = [start for start in ours if start in theirs and ours[start][:2] != theirs[start][:2]]
    names = named_addresses(header)
    report["addresses"], report["missing"] = find_addresses(names, ours, theirs)
    elsewhere = [name for name, (mine, their, _) in report["addresses"].items() if mine != their]
    same_places = not moved and len(ours) == len(theirs)
    tables = [start for start in ours if same_places and ours[start].tables != theirs[start].tables]
    lines = [f"// functions: {len(ours)} on ours, {len(theirs)} on theirs; {len(moved)} of ours not at the same place, "
             f"{len(changed)} there with other code, {len(tables)} with another jump table",
             f"// addresses.h: {len(names)} addresses, {len(names) - len(report['missing'])} found, {len(elsewhere)} moved"]
    report["same"] = same_places and not elsewhere and not report["missing"] and not any(
        confidence == "its code changed" for _, _, confidence in report["addresses"].values())
    if not report["same"]:
        lines.append("// Not the same layout: it needs its own addresses.h, config and runtime.")
    elif changed or tables:
        lines.append("// Same places, same addresses: the release entry, once games/%s/config/ is checked for these functions: "
                     % report["id"] + ", ".join("%08X" % start for start in sorted({*changed, *tables})))
    else:
        lines.append("// Same functions, same addresses: the release entry is all it needs.")
    return "\n".join(lines) + "\n"


def wiiu(text, game, hooks):
    """What supporting a Wii U title takes. `game`: its game.txt; `hooks`: its hooks.txt."""
    fields = dict(line.split(": ", 1) for line in text.splitlines() if ": " in line)
    name, game_id = re.match(r"(.*) \((\w+)\)$", fields["Game"]).groups()
    path = re.search(r"^wiiu_rpx=(.*)$", game, re.M).group(1)
    # A game without names has its addresses after the list, one section an executable.
    needed = [line.split("#")[0].strip() for line in re.split(r"^\[", hooks, maxsplit=1, flags=re.M)[0].splitlines()]
    needed = [line for line in needed if line and not line.startswith("?")]
    version = re.match(r"\d+", fields["Version"]).group()
    sums, rows, lines = [], [], []
    for which, shown in (("Executable", "1.0"), ("Executable of the update", version)):
        if which not in fields:
            continue
        sums.append(re.search(r"SHA-256 ([0-9a-f]{64})", fields[which]).group(1))
        rows.append(f'        {{ "{shown}", "{path}", "{sums[-1]}" }},\n')
        held = re.search(re.escape(which) + r", CRC-32 of its \d+ names:\n((?:[0-9a-f]+\n?)*)", text)
        if not held:
            raise SystemExit(f"error: the file does not list the names of its {which.lower()}")
        digits = held.group(1).replace("\n", "")
        names = {digits[i:i + 8] for i in range(0, len(digits), 8)}
        missing = [hook for hook in needed if "%08x" % zlib.crc32(hook.encode()) not in names]
        lines.append(f"// {which}: {len(needed) - len(missing)} of {len(needed)} hooks"
                     + ("".join(f"\n//   missing: {hook}" for hook in missing) or ", all there") + "\n")
    return (f"// {name}, {fields.get('Product', 'not known')}, from a player's report. Install it before its version is said tried.\n"
            + "".join(lines) + f"// games/{game_id}/game.txt: append to each list it is not in\n"
            f"wiiu_titles=...,{fields['Title ID']}\nwiiu_rpx_sha256=...,{','.join(sums)}\n"
            "// src/launcher/launcher_games.cpp, the game's WiiURelease rows\n" + "".join(rows))


def self_test():
    report = parse("""Edition report (Arkeyan-Builder 0.9.5)
Game: Skylanders Trap Team (trapteam)
Title ID: 41560911
Media ID: 44D8BCCF
Version: 0.0.0.14
Region: 000000FF (North America)
Languages: text en, fr; voices en, fr
default.xex: 1000 bytes, SHA-256 """ + "a" * 64 + """
Loaded image: 4096 bytes at 82000000, SHA-256 """ + "b" * 64 + """
Supported releases:
- Europe: different game code
Result: not supported yet: the game code differs from every supported release
Addresses on this disc: 2 of 3 found (the supported release's, then this disc's)
- GAME_HOOK_A 82100000 82100040 sure
- Global 82800000 82800100 likely
Not found:
- GAME_HOOK_B 82200000 not found
""")
    assert report["id"] == "trapteam" and report["label"] == "North America" and report["version"] == 0x0E
    text = entries(report)
    assert '{ "North America", 0x41560911, 0x44D8BCCF, 0x0000000E,' in text and "b" * 64 in text
    header = ("#pragma once\n#define GAME_HOOK_A sub_82100000 // a\n#define GAME_HOOK_B \\\n    sub_82200000\n"
              "namespace game\n{\n    constexpr uint32_t Global = 0x82800000;\n    constexpr uint32_t Count = 12;\n}\n")
    made = edition_header(header, report)
    assert "#define GAME_HOOK_A sub_82100040 // a\n" in made
    assert "// NOT FOUND on this edition: #define GAME_HOOK_B \\\n// NOT FOUND on this edition:     sub_82200000\n" in made
    assert "constexpr uint32_t Global = 0x82800100; // check: likely\n" in made and "Count = 12;" in made
    header_only = parse(text_of_header_only())
    assert "only the XEX header differs" in entries(header_only)
    test_maps()
    crc = lambda *names: "".join("%08x" % zlib.crc32(name) for name in names)
    title = ("Arkeyan Launcher 0.10.2: a Wii U edition it doesn't know\nGame: Skylanders: Imaginators (Wii U) (imaginators_wiiu)\n"
             "Product: BL6E (North America)\nTitle ID: 00050000101FB200\nVersion: 16 (update)\n"
             "Executable: 9 bytes, SHA-256 " + "a" * 64 + "\nExecutable of the update: 9 bytes, SHA-256 " + "b" * 64 +
             "\nExecutable, CRC-32 of its 2 names:\n" + crc(b"one") + "\n" + crc(b"two") +
             "\nExecutable of the update, CRC-32 of its 1 names:\n" + crc(b"two") + "\n")
    text = wiiu(title, "id=x\nwiiu_rpx=code/a.rpx\n", "# names\none # why\n?gone\ntwo\n")
    assert "// Executable: 2 of 2 hooks, all there\n" in text
    assert "// Executable of the update: 1 of 2 hooks\n//   missing: one\n" in text and "gone" not in text
    assert "wiiu_titles=...,00050000101FB200\n" in text and f"wiiu_rpx_sha256=...,{'a' * 64},{'b' * 64}\n" in text
    assert '{ "16", "code/a.rpx", "' + "b" * 64 in text and "BL6E (North America)" in text
    print("from_report: 23 checks passed")


def test_maps():
    """Invented maps: the same layout, then a function inserted, one changed and the data moved."""
    def text(lines):
        return "Functions: x\nSections: x\nCode: address, words, hash, calls, addresses, jump tables\n" + lines

    ours = read_map(text("82100000 4 AA 82100010,82100030 82800000 -\n82100010 2 BB - - -\n82100020 2 BB - - -\n"
                         "82100030 8 CC - 82800004 77\n82100050 3 DD 82100020 - -\n"))
    assert len(ours) == 5 and ours[0x82100000].calls == [0x82100010, 0x82100030] and ours[0x82100030].tables == "77"
    header = ("#define GAME_HOOK_A sub_82100000\n#define GAME_HOOK_B \\\n    sub_82100010\n"
              "constexpr uint32_t Inside = 0x82100004;\nconstexpr uint32_t Global = 0x82800000;\n"
              "constexpr uint32_t Twin = 0x82100020;\nconstexpr uint32_t Changed = 0x82100030;\n"
              "constexpr uint32_t Unknown = 0x82900000;\n")
    known = header.replace("constexpr uint32_t Unknown = 0x82900000;\n", "")
    report = {"id": "trapteam"}
    assert "the release entry is all it needs" in compare(report, ours, dict(ours), known) and report["same"]
    other_table = {**ours, 0x82100030: ours[0x82100030]._replace(tables="78")}
    assert "is checked for these functions: 82100030\n" in compare(report, ours, other_table, known) and report["same"]
    other_code = {**ours, 0x82100000: ours[0x82100000]._replace(hash="AB")}
    assert "Not the same layout" in compare(report, ours, other_code, known) and not report["same"]
    theirs = read_map(text("82100000 1 EE - - -\n82100004 4 AA 82100014,82100034 82800100 -\n82100014 2 BB - - -\n"
                           "82100024 2 BB - - -\n82100034 9 CF - 82800104 77\n82100058 3 DD 82100024 - -\n"))
    assert "Not the same layout" in compare(report, ours, theirs, header)
    found = report["addresses"]
    assert found["GAME_HOOK_A"] == (0x82100000, 0x82100004, "sure")
    assert found["GAME_HOOK_B"] == (0x82100010, 0x82100014, "call graph") and found["Twin"][1] == 0x82100024
    assert found["Inside"][1] == 0x82100008 and found["Global"][1:] == (0x82800100, "sure")
    assert found["Changed"][1:] == (0x82100034, "its code changed") and report["missing"] == ["Unknown"]


def text_of_header_only():
    return ("Game: Skylanders Swap Force (swapforce)\nTitle ID: 415608E9\nMedia ID: 12345678\nVersion: 0.0.0.14\n"
            "Region: 000000FF (North America)\ndefault.xex: 1 bytes, SHA-256 " + "c" * 64 + "\nLoaded image: 2 bytes at "
            "82000000, SHA-256 " + "d" * 64 + "\nResult: supported, the same game code as USA, Australia (only the disc "
            "header differs)\n")


def main(argv):
    if argv[1:] == ["--self-test"]:
        return self_test()
    if len(argv) < 2:
        raise SystemExit(__doc__)
    text = open(argv[1], encoding="utf-8").read()
    if game := re.search(r"^Game: .* \((\w+_wiiu)\)$", text, re.M):
        read = lambda name: open(f"{folder(game.group(1))}/{name}", encoding="utf-8").read()
        print(wiiu(text, read("game.txt"), read("hooks.txt")), end="")
        return
    report = parse(text)
    if "--ours" in argv:
        ours = read_map(open(argv[argv.index("--ours") + 1], encoding="utf-8").read())
        header = open(f"{folder(report['id'])}/addresses.h", encoding="utf-8").read()
        print(compare(report, ours, read_map(text), header), end="")
    print(entries(report), end="")
    if report.get("same"):
        return
    if report["addresses"] or report["missing"]:
        found = sum(1 for _, _, c in report["addresses"].values() if not c.startswith("ambiguous"))
        print(f"// {found} addresses found, {len(report['missing'])} not found")
        if "--write" in argv:
            header = open(f"{folder(report['id'])}/addresses.h", encoding="utf-8").read()
            path = f"{folder(report['id'])}/editions/{report['Media ID']}/addresses.h"
            os.makedirs(os.path.dirname(path), exist_ok=True)
            open(path, "w", encoding="utf-8").write(edition_header(header, report))
            print(f"// wrote {path[len(ROOT) + 1:]}: build it with -DARKEYAN_EDITION={report['Media ID']}")


if __name__ == "__main__":
    main(sys.argv)
