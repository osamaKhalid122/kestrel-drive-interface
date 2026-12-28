#!/usr/bin/env python3
"""Kestrel Drive Interface (KDI-1) - WP8 coverage union.

Reads a harvested coverage variant directory (<n>_<obj>.gcda/.gcno, <n>.src) and
reports, per production module, the union of line, branch and condition (MCDC)
coverage over every test executable that links the module. gcc names objects
<exe>-<module> when several sources share one link; the module part is used.

Output lines: MODULE <name> L<pct> B<pct> M<pct> objects=<k>
Exit 1 if any module is below 100% on any metric, or if the variant directory
holds no .gcda file at all (WP8-F2). Exit 2 on a gcov error or usage error.
A directory whose .gcda files are all excluded test/stub objects prints
"NOTE only test/stub coverage objects" and exits 0; run_local.sh decides
whether that NOTE is acceptable for the WP.
"""
import glob
import gzip
import json
import os
import shutil
import subprocess
import sys
import tempfile


# Explicit exclusions (WP8-12): Unity by exact name, test sources by the test_ prefix,
# and anything compiled from a tests/, stubs/ or fakes/ directory (by recorded source path).
EXCLUDED_DIRS = ("tests", "stubs", "fakes")


def is_excluded(mod, src_path):
    if mod == "unity" or mod.startswith("test_"):
        return True
    parts = src_path.replace("\\", "/").split("/")[:-1]
    return any(p in EXCLUDED_DIRS for p in parts)


def pct(done, total):
    if total == 0:
        return 100.0
    return 100.0 * done / total


def main(argv):
    if len(argv) != 2:
        print("usage: coverage_union.py <variant_dir>", file=sys.stderr)
        return 2
    vdir = argv[1]
    if not os.path.isdir(vdir):
        print("ERROR variant directory not found: " + vdir, file=sys.stderr)
        return 2
    gcda_files = sorted(glob.glob(os.path.join(vdir, "*.gcda")))
    if not gcda_files:
        print("FAIL no .gcda coverage files in variant directory")
        return 1
    mods = {}
    rc = 0
    for gc in gcda_files:
        tag = os.path.basename(gc)[:-5]
        idx, _, base = tag.partition("_")
        mod = base.rsplit("-", 1)[-1] if "-" in base else base
        src_file = os.path.join(vdir, idx + ".src")
        src_path = ""
        if os.path.isfile(src_file):
            with open(src_file, "r", encoding="utf-8", errors="replace") as fh:
                src_path = fh.read().strip()
        if is_excluded(mod, src_path):
            continue
        gcno = os.path.join(vdir, tag + ".gcno")
        if not os.path.isfile(gcno):
            print("ERROR missing gcno for " + tag, file=sys.stderr)
            return 2
        tmp = tempfile.mkdtemp(prefix="covu_")
        try:
            shutil.copy2(gc, os.path.join(tmp, base + ".gcda"))
            shutil.copy2(gcno, os.path.join(tmp, base + ".gcno"))
            res = subprocess.run(["gcov", "-b", "-g", "-j", base + ".gcda"], cwd=tmp,
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT, check=False)
            js = os.path.join(tmp, base + ".gcov.json.gz")
            if not os.path.isfile(js):
                print("ERROR gcov failed for " + tag + ": " + res.stdout.decode(errors="replace"),
                      file=sys.stderr)
                return 2
            with gzip.open(js) as fh:
                data = json.load(fh)
        finally:
            shutil.rmtree(tmp, ignore_errors=True)
        want = mod + ".c"
        files = [f for f in data["files"] if os.path.basename(f["file"]) == want]
        # Harvested .src stores the object directory, not the source path.
        # The gcov JSON keeps the source path, so tests/, stubs/ and fakes/ are excluded here.
        if any(is_excluded(mod, f["file"]) for f in files):
            continue
        if not files:
            files = [f for f in data["files"] if "/tests/" not in f["file"]][:1]
        m = mods.setdefault(mod, {"lines": {}, "branches": {}, "conds": {}, "n": 0,
                                  "conds_seen": False, "branches_seen": False})
        m["n"] += 1
        for f in files:
            for ln in f["lines"]:
                key = ln["line_number"]
                m["lines"][key] = m["lines"].get(key, False) or ln["count"] > 0
                if ln["branches"]:
                    m["branches_seen"] = True
                if ln["conditions"]:
                    m["conds_seen"] = True
                for i, br in enumerate(ln["branches"]):
                    if br.get("throw", False):
                        continue
                    bk = (key, br["source_block_id"], br["destination_block_id"], i)
                    m["branches"][bk] = m["branches"].get(bk, False) or br["count"] > 0
                for i, cd in enumerate(ln["conditions"]):
                    ck = (key, i)
                    # "covered" is a count; the uncovered outcomes are listed per sense.
                    nt = set(cd.get("not_covered_true", []))
                    nf = set(cd.get("not_covered_false", []))
                    if ck in m["conds"]:
                        pnt, pnf = m["conds"][ck]
                        nt &= pnt
                        nf &= pnf
                    m["conds"][ck] = (nt, nf)
                    m.setdefault("cond_total", {})[ck] = cd["count"]
    if not mods:
        print("NOTE only test/stub coverage objects")
        return 0
    for mod in sorted(mods):
        m = mods[mod]
        lp = pct(sum(1 for v in m["lines"].values() if v), len(m["lines"]))
        bp = pct(sum(1 for v in m["branches"].values() if v), len(m["branches"]))
        tot = sum(m.get("cond_total", {}).values())
        cov = tot - sum(len(a) + len(b) for a, b in m["conds"].values())
        mp = pct(cov, tot)
        missing = ""
        if m["branches_seen"] and not m["conds_seen"]:
            # No condition records although the module has branches: built without
            # -fcondition-coverage. Never report a fabricated MCDC figure.
            missing = " NO_CONDITION_COVERAGE"
            mp = 0.0
        print("MODULE %s L%.2f B%.2f M%.2f objects=%d%s" % (mod, lp, bp, mp, m["n"], missing))
        if missing or lp < 100.0 or bp < 100.0 or mp < 100.0:
            rc = 1
    return rc


if __name__ == "__main__":
    sys.exit(main(sys.argv))
