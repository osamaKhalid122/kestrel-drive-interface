#!/usr/bin/env python3
"""KDI-1 WP8: FR-12 cppcheck/MISRA allowlist checker (fixed-string, keyed entries).

Allowlist entry format (WP2-FR-12):
    DEV-ID | relative/file | cppcheck-rule-id | line_or_symbol
A line-less legacy entry (DEV-ID | file | rule) is accepted as a NOTE by default
and rejected with --strict-fr12.

Matching is fixed-string on (file, rule, line). Symbol keys match the symbol
name as a whole word in the finding message. No regex is interpreted from the
allowlist; entries containing regex metacharacters are rejected.

Failures:
  - malformed or regex-bearing allowlist entry
  - cppcheck error/warning (never allowlistable)
  - undocumented finding (no entry matches)
  - stale entry (entry matches no finding in any supplied report)

Usage:
  check_cppcheck_allowlist.py --allowlist FILE --root WP_DIR [--strict-fr12]
                              REPORT [REPORT ...]
  check_cppcheck_allowlist.py --allowlist FILE --format-only [--strict-fr12]
Exit: 0 pass (notes allowed), 1 gate failure, 2 usage error.
"""
import argparse
import os
import re
import sys

FINDING_RE = re.compile(
    r"^(.*?):(\d+):(\d+):\s+(error|warning|style|performance|portability|information):\s+(.*)\[([^\]]+)\]\s*$")
DEV_RE = re.compile(r"^DEV-[0-9]+$")
LITERAL_RE = re.compile(r"^[A-Za-z0-9_./:+-]+$")


def parse_allowlist(path):
    entries = []
    problems = []
    with open(path, "r", encoding="utf-8") as fh:
        for lineno, raw in enumerate(fh, 1):
            line = raw.strip()
            if not line or line.startswith("#"):
                continue
            parts = [p.strip() for p in line.split("|")]
            if len(parts) not in (3, 4):
                problems.append("line %d: expected 3 or 4 '|'-separated fields: %s" % (lineno, line))
                continue
            if not DEV_RE.match(parts[0]):
                problems.append("line %d: bad DEV-ID: %s" % (lineno, line))
                continue
            bad = [p for p in parts[1:] if not LITERAL_RE.match(p)]
            if bad:
                problems.append("line %d: empty field or regex metacharacter (fixed-string keys only): %s"
                                % (lineno, line))
                continue
            if parts[1] == "nofile" or parts[2] == "checkersReport":
                problems.append("line %d: informational cppcheck lines cannot be allowlisted: %s" % (lineno, line))
                continue
            entries.append({
                "lineno": lineno,
                "dev": parts[0],
                "file": parts[1],
                "rule": parts[2],
                "key": parts[3] if len(parts) == 4 else None,
                "hits": 0,
            })
    return entries, problems


def parse_report(path, root):
    findings = []
    with open(path, "r", encoding="utf-8", errors="replace") as fh:
        for raw in fh:
            m = FINDING_RE.match(raw.strip())
            if not m:
                continue
            fpath, line, _col, sev, msg, rule = m.groups()
            if os.path.isabs(fpath):
                rel = os.path.relpath(os.path.realpath(fpath), os.path.realpath(root))
            else:
                rel = os.path.normpath(fpath)
            findings.append({"file": rel, "line": line, "sev": sev, "msg": msg, "rule": rule})
    return findings


def entry_matches(entry, finding):
    if entry["file"] != finding["file"] or entry["rule"] != finding["rule"]:
        return False
    key = entry["key"]
    if key is None:
        return True
    if key.isdigit():
        return key == finding["line"]
    return re.search(r"(?<![A-Za-z0-9_])" + re.escape(key) + r"(?![A-Za-z0-9_])", finding["msg"]) is not None


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--allowlist", required=True)
    ap.add_argument("--root", default=".")
    ap.add_argument("--strict-fr12", action="store_true")
    ap.add_argument("--format-only", action="store_true")
    ap.add_argument("--deviations", help="WP docs/deviations.md; every DEV-ID must appear in it")
    ap.add_argument("reports", nargs="*")
    args = ap.parse_args(argv)

    try:
        entries, problems = parse_allowlist(args.allowlist)
    except OSError as exc:
        print("ERROR: %s" % exc, file=sys.stderr)
        return 2
    failed = False
    for p in problems:
        print("FAIL allowlist format: %s" % p)
        failed = True
    unkeyed = [e for e in entries if e["key"] is None]
    if unkeyed:
        level = "FAIL"
        print("%s FR-12: %d/%d entries keyed to file+rule only (no line/symbol)"
              % (level, len(unkeyed), len(entries)))
        failed = True
    # Every entry must resolve to an existing file and an existing line (or a symbol
    # present in that file), and its DEV-ID must be recorded in docs/deviations.md.
    dev_text = None
    if args.deviations:
        try:
            with open(args.deviations, "r", encoding="utf-8", errors="replace") as fh:
                dev_text = fh.read()
        except OSError:
            print("FAIL deviations file missing: %s" % os.path.basename(args.deviations))
            failed = True
            dev_text = ""
    else:
        print("FAIL --deviations not supplied; DEV-ID cross-check is mandatory")
        failed = True
    for e in entries:
        if dev_text is not None and not re.search(
                r"(?<![A-Za-z0-9_-])" + re.escape(e["dev"]) + r"(?![A-Za-z0-9_-])", dev_text):
            print("FAIL allowlist line %d: %s is not recorded in docs/deviations.md" % (e["lineno"], e["dev"]))
            failed = True
        if args.format_only and not args.deviations:
            continue
        fpath = os.path.join(args.root, e["file"])
        if not os.path.isfile(fpath):
            print("FAIL allowlist line %d: file does not exist: %s" % (e["lineno"], e["file"]))
            failed = True
            continue
        key = e["key"]
        if key is None:
            continue
        with open(fpath, "r", encoding="utf-8", errors="replace") as fh:
            src_lines = fh.read().splitlines()
        if key.isdigit():
            if int(key) < 1 or int(key) > len(src_lines):
                print("FAIL allowlist line %d: line %s does not exist in %s" % (e["lineno"], key, e["file"]))
                failed = True
        elif not any(re.search(r"(?<![A-Za-z0-9_])" + re.escape(key) + r"(?![A-Za-z0-9_])", sl)
                     for sl in src_lines):
            print("FAIL allowlist line %d: symbol %s not found in %s" % (e["lineno"], key, e["file"]))
            failed = True
    if args.format_only:
        if not failed:
            print("PASS format: %d entries, %d keyed to line/symbol" % (len(entries), len(entries) - len(unkeyed)))
        return 1 if failed else 0
    if not args.reports:
        print("ERROR: no cppcheck report supplied", file=sys.stderr)
        return 2

    findings = []
    for rep in args.reports:
        try:
            findings.extend(parse_report(rep, args.root))
        except OSError as exc:
            print("ERROR: %s" % exc, file=sys.stderr)
            return 2

    documented = 0
    undocumented = 0
    seen = set()
    info = set()
    for f in findings:
        ident = (f["file"], f["line"], f["rule"], f["msg"])
        if ident in seen:
            continue
        # cppcheck informational lines (e.g. "nofile:0:0: information: Active checkers
        # ... [checkersReport]") are not findings: they are counted separately and can
        # never match or satisfy an allowlist entry.
        if f["sev"] == "information" or f["file"] == "nofile" or f["rule"] == "checkersReport":
            info.add(ident)
            continue
        seen.add(ident)
        if f["sev"] in ("error", "warning"):
            print("FAIL cppcheck %s: %s:%s [%s]" % (f["sev"], f["file"], f["line"], f["rule"]))
            failed = True
            continue
        if f["sev"] == "information":
            continue
        matched = [e for e in entries if entry_matches(e, f)]
        if matched:
            documented += 1
            for e in matched:
                e["hits"] += 1
        else:
            undocumented += 1
            print("FAIL undocumented: %s:%s [%s]" % (f["file"], f["line"], f["rule"]))
            failed = True
    stale = [e for e in entries if e["hits"] == 0]
    for e in stale:
        print("FAIL stale allowlist entry line %d: %s | %s | %s | %s"
              % (e["lineno"], e["dev"], e["file"], e["rule"], e["key"] if e["key"] else "-"))
        failed = True
    print("SUMMARY: %d documented, %d undocumented, %d stale entries, %d findings, %d information"
          % (documented, undocumented, len(stale), len(seen), len(info)))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
