#!/usr/bin/env python3
"""Reverse DEV cross-check with the "No tool finding expected" marker.

Marker (exact, case-sensitive):
  No tool finding expected: <reason>
The marker may be a whole line, or appear inside a deviations.md table row.
It applies to the DEV ids on the same line. If that line has no DEV id, it
applies to the DEV ids on the nearest preceding line that contains one.
The reason is the text after the colon, up to the next '|' or end of line,
trimmed. An empty reason fails.

A marked record passes even when the allowlist does not reference it, and is
listed for Review sign-off. A marked record that a finding does reference also
passes. An unmarked DEV id with the WP prefix that the allowlist does not
reference fails, unless the record uses an existing exemption phrase
("not a cppcheck", "not an allowlist", "not a MISRA").

Usage: kdi1_dev_reverse.py <allowlist> <deviations.md> <DEV-prefix>
"""
import re
import sys

DEV_RE = re.compile(r"(?<![A-Za-z0-9_])DEV-[0-9]+(?![A-Za-z0-9_-])")
MARK = "No tool finding expected:"


def ids_on(line):
    return DEV_RE.findall(line)


def main(argv):
    if len(argv) != 4:
        print("usage: kdi1_dev_reverse.py <allowlist> <deviations.md> <prefix>")
        return 2
    allow_path, dev_path, pfx = argv[1], argv[2], argv[3]
    used = set()
    for line in open(allow_path, encoding="utf-8", errors="replace"):
        if line.lstrip().startswith("#"):
            continue
        parts = line.split("|")
        if parts:
            ident = parts[0].strip()
            if ident:
                used.add(ident)
    marked = {}  # id -> reason
    bad_marker = []
    records = {}  # id -> exempt by old phrase
    prev_ids = []
    lines = open(dev_path, encoding="utf-8", errors="replace").read().splitlines()
    for n, line in enumerate(lines, 1):
        here = ids_on(line)
        if here:
            prev_ids = here
        low = line.lower()
        exempt = ("not a cppcheck" in low) or ("not an allowlist" in low) or ("not a misra" in low)
        for ident in here:
            if ident.startswith(pfx):
                records[ident] = records.get(ident, False) or exempt
        if MARK in line:
            after = line.split(MARK, 1)[1]
            reason = after.split("|", 1)[0].strip()
            targets = here if here else prev_ids
            if reason == "":
                bad_marker.append((n, targets))
                continue
            for ident in targets:
                marked[ident] = reason
    fails = 0
    for n, targets in bad_marker:
        who = " ".join(targets) if targets else "(no DEV id)"
        print("FAIL DEV cross-check: empty reason on 'No tool finding expected:' at deviations.md:%d (%s)" % (n, who))
        fails += 1
    missing = []
    for ident, exempt in sorted(records.items()):
        if ident in used or exempt or ident in marked:
            continue
        missing.append(ident)
    for ident in sorted(marked):
        print("MARKED no tool finding expected: %s: %s (Review sign-off)" % (ident, marked[ident]))
    if missing:
        print("FAIL DEV cross-check: in deviations.md but not referenced by the allowlist: " + " ".join(missing))
        fails += 1
    if fails == 0:
        print("PASS DEV cross-check (allowlist <-> deviations.md, prefix %s)" % pfx)
        return 0
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
