#!/usr/bin/env python3
"""Structural bounded-loop stage.

Every for/while/do loop keyword in each CMake production TU, in every analysed
config (host, and each target define, REV_D 0 and 1), must have a matching
src/<file>.c:<line> entry in docs/bounded_loops.md. <line> is the line of the
loop keyword in that source file.

Accepted doc tokens, in table rows or elsewhere in the file:
  `src/<file>.c:<line>`     backticked
  src/<file>.c:<line>       bare, as used by existing bounded_loops.md tables
A token is a match only when the path is exactly src/<file>.c.

The while that closes a do-while is part of that do loop and is not a separate
entry. Loops are found after preprocessing, so comments and string literals do
not count. A loop produced by macro expansion is attributed to the line gcc
records for the expanded tokens, which is the invocation line in the TU when
the expansion is attributed there. A loop keyword that exists only in a macro
definition and is never expanded into the TU is not required. Loops whose
attributed file is not the production TU (for example a header) are ignored.

Missing docs/bounded_loops.md, a loop with no entry, or an entry whose line is
not a loop keyword in any analysed config, fails.

Usage: kdi1_bounded_loops.py <root>
"""
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import kdi1_analysis_set as aset


def configs_for(root, sources, macros):
    cfgs = [("host", None)]
    target_cfgs = list(macros)
    if any("target" in c for c in sources.values()) and not target_cfgs:
        target_cfgs = [None]
    for mac in target_cfgs:
        cfgs.append(("target", mac))
    for opt in aset.freertos_options(root):
        bases = target_cfgs if target_cfgs else [None]
        for base in bases:
            cfgs.append(("freertos", (base, opt)))
    return cfgs


def preprocess(src, root, cfg, mac, rev, incs):
    cmd = ["gcc", "-std=c11", "-E", "-DBUILD_PROFILE_DEBUG", "-DKDI1_BOARD_REV_D=" + rev,
           "-DSAFETY_CTRL_BOARD_REV_D=" + rev]
    if cfg == "target" and mac:
        cmd.append("-D" + mac + "=1")
    if cfg == "freertos":
        base, opt = mac
        if base and not str(base).startswith("<"):
            cmd.append("-D" + base + "=1")
        cmd.append("-D" + opt + "=1")
    cmd += incs + [src]
    r = subprocess.run(cmd, capture_output=True, text=True)
    return r.returncode, r.stdout, r.stderr


def strip_comments(text):
    out = []
    i = 0
    n = len(text)
    while i < n:
        if text.startswith("/*", i):
            j = text.find("*/", i + 2)
            if j < 0:
                out.append("\n" * text[i:].count("\n"))
                break
            out.append("\n" * text[i:j + 2].count("\n"))
            i = j + 2
            continue
        if text.startswith("//", i):
            j = text.find("\n", i)
            if j < 0:
                break
            i = j
            continue
        out.append(text[i])
        i += 1
    return "".join(out)


def _defined(name, defs):
    return name in defs


def eval_cond(expr, defs):
    """Evaluate a small subset of #if expressions. None means unknown."""
    e = expr.strip()
    m = re.fullmatch(r"defined\s*\(\s*([A-Za-z_][A-Za-z0-9_]*)\s*\)", e)
    if m:
        return _defined(m.group(1), defs)
    m = re.fullmatch(r"!\s*defined\s*\(\s*([A-Za-z_][A-Za-z0-9_]*)\s*\)", e)
    if m:
        return not _defined(m.group(1), defs)
    m = re.fullmatch(r"\(?\s*([A-Za-z_][A-Za-z0-9_]*)\s*!=\s*0\s*\)?", e)
    if m:
        return defs.get(m.group(1), "0") != "0"
    m = re.fullmatch(r"\(?\s*([A-Za-z_][A-Za-z0-9_]*)\s*==\s*0\s*\)?", e)
    if m:
        return defs.get(m.group(1), "0") == "0"
    return None


def conditional_preprocessed(src, defs):
    """Keep lines active under defs, blank the rest. Used when gcc -E cannot
    include a header (for example FreeRTOS.h is not vendored). Line numbers stay
    the source line numbers. Unknown conditions keep both branches."""
    text = strip_comments(open(src, encoding="utf-8", errors="replace").read())
    lines = text.splitlines()
    # stack entries: (parent_active, this_active, seen_true)
    stack = []
    out = ['# 1 "%s"' % os.path.basename(src)]

    def active():
        return all(item[1] for item in stack)

    for line in lines:
        s = line.strip()
        m = re.match(r"#\s*(ifdef|ifndef|if|elif|else|endif)\b(.*)$", s)
        if m:
            kind, rest = m.group(1), m.group(2)
            if kind in ("ifdef", "ifndef", "if"):
                parent = active()
                if kind == "ifdef":
                    val = _defined(rest.strip(), defs)
                elif kind == "ifndef":
                    val = not _defined(rest.strip(), defs)
                else:
                    val = eval_cond(rest, defs)
                if val is None:
                    val = True
                stack.append([parent, parent and bool(val), bool(val)])
            elif kind == "elif" and stack:
                parent, _cur, seen = stack[-1]
                val = eval_cond(rest, defs)
                if val is None:
                    val = True
                take = parent and (not seen) and bool(val)
                stack[-1] = [parent, take, seen or bool(val)]
            elif kind == "else" and stack:
                parent, _cur, seen = stack[-1]
                stack[-1] = [parent, parent and (not seen), True]
            elif kind == "endif" and stack:
                stack.pop()
            out.append("")
            continue
        out.append(line if active() else "")
    return "\n".join(out) + "\n"


def strip_strings(text):
    out = []
    i = 0
    n = len(text)
    while i < n:
        ch = text[i]
        if ch in "\"'":
            q = ch
            out.append(" ")
            i += 1
            while i < n:
                if text[i] == "\\":
                    i += 2
                    continue
                if text[i] == q:
                    i += 1
                    break
                i += 1
            continue
        out.append(ch)
        i += 1
    return "".join(out)


def loops_in_preprocessed(text, tu_base):
    """Return set of line numbers of loop keywords attributed to tu_base."""
    found = set()
    cur_file = None
    cur_line = 0
    # pending do-while closers: count of do keywords whose closing while is still ahead
    # We scan tokens in order and track brace depth for do bodies.
    tokens_by_line = []
    for raw in text.splitlines():
        m = re.match(r'#\s+(\d+)\s+"([^"]+)"', raw)
        if m:
            cur_line = int(m.group(1))
            cur_file = os.path.basename(m.group(2))
            continue
        if raw.startswith("#"):
            cur_line += 1
            continue
        line_no = cur_line
        cur_line += 1
        if cur_file != tu_base:
            continue
        tokens_by_line.append((line_no, strip_strings(raw)))
    # token stream with line numbers
    stream = []
    for line_no, raw in tokens_by_line:
        for tok in re.findall(r"[A-Za-z_][A-Za-z0-9_]*|[{};]", raw):
            stream.append((tok, line_no))
    do_wait = []  # stack of states: ('body', depth_at_do) then ('expect_while')
    depth = 0
    i = 0
    while i < len(stream):
        tok, line_no = stream[i]
        if tok == "{":
            depth += 1
        elif tok == "}":
            depth -= 1
            # if a do body just closed, next while closes the do
            if do_wait and do_wait[-1][0] == "braced" and depth == do_wait[-1][1]:
                do_wait[-1] = ("expect_while", depth)
        if tok == "do":
            found.add(line_no)
            # look ahead: if next token is '{', braced body
            nxt = stream[i + 1][0] if i + 1 < len(stream) else ""
            if nxt == "{":
                do_wait.append(("braced", depth))
            else:
                do_wait.append(("unbraced", depth))
        elif tok == "while":
            if do_wait and do_wait[-1][0] == "expect_while":
                do_wait.pop()
            elif do_wait and do_wait[-1][0] == "unbraced":
                # unbraced do body ends at the while after the statement
                do_wait.pop()
            else:
                found.add(line_no)
        elif tok == "for":
            found.add(line_no)
        elif tok == ";" and do_wait and do_wait[-1][0] == "unbraced":
            do_wait[-1] = ("expect_while", depth)
        i += 1
    return found


def doc_entries(path):
    text = open(path, encoding="utf-8", errors="replace").read()
    ents = set()
    for m in re.finditer(r"`?(src/[A-Za-z0-9_./-]+\.c):(\d+)`?", text):
        ents.add((m.group(1), int(m.group(2))))
    return ents


def include_dirs(root):
    incs = []
    for d in ("include", "src", "src/stubs", "contracts/include", "contracts/stubs",
              "contracts/frozen", "contracts/wp1", "contracts/wp2", "contracts/upstream",
              "tests", "tests/stubs", "tests/fakes"):
        p = os.path.join(root, d)
        if os.path.isdir(p):
            incs.append("-I" + p)
    kdi1 = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    for sib in ("safety_ctrl", "platform", "can_inv", "vbat", "eth_net", "service", "supervision"):
        p = os.path.join(kdi1, sib, "include")
        if os.path.isdir(p):
            incs.append("-I" + p)
    # nested _wip: sibling includes live at kdi1 root, two levels above _wip/<name>
    parent = os.path.dirname(root)
    if os.path.basename(parent) == "_wip":
        kroot = os.path.dirname(parent)
        for sib in ("safety_ctrl", "platform", "can_inv", "vbat", "eth_net", "service", "supervision"):
            p = os.path.join(kroot, sib, "include")
            if os.path.isdir(p) and ("-I" + p) not in incs:
                incs.append("-I" + p)
    return incs


def main(argv):
    if len(argv) != 2:
        print("usage: kdi1_bounded_loops.py <root>")
        return 2
    root = os.path.realpath(argv[1])
    doc = os.path.join(root, "docs", "bounded_loops.md")
    if not os.path.isfile(doc):
        print("FAIL bounded loops: docs/bounded_loops.md missing")
        return 1
    sources, macros, _rev, err = aset.cmake_matrix(root)
    if not sources:
        print("FAIL bounded loops: CMakeLists.txt lists no production src/*.c")
        return 1
    wp = os.path.basename(root).upper()
    for mac in aset.target_macros_from_build(root, wp):
        if mac not in macros:
            macros.append(mac)
    incs = include_dirs(root)
    fr_opts = aset.freertos_options(root)
    fails = 0
    if fr_opts:
        import kdi1_freertos_inc as frinc
        info, ferr = frinc.resolve(root)
        if ferr:
            print(ferr)
            print("FAIL bounded loops: TARGET+USE_FREERTOS config cannot include the FreeRTOS kernel")
            fails += 1
        else:
            for d in info["includes"]:
                incs.append("-I" + d)
            print("bounded loops FreeRTOS includes: %s; tskKERNEL_VERSION_NUMBER %s" % (info["kernel"], info["version"]))
    loops = set()  # (rel, line)
    fallback_noted = False
    for rel, cfgs in sorted(sources.items()):
        src = os.path.join(root, rel)
        if not os.path.isfile(src):
            print("FAIL bounded loops: production TU missing: " + rel)
            fails += 1
            continue
        for cfg, mac in configs_for(root, sources, macros):
            if cfg == "host" and "host" not in cfgs:
                continue
            if cfg == "target" and "target" not in cfgs:
                continue
            if cfg == "freertos" and "target" not in cfgs and "host" not in cfgs:
                continue
            for rev in ("0", "1"):
                rc, out, errtxt = preprocess(src, root, cfg, mac, rev, incs)
                if rc != 0:
                    defs = {"BUILD_PROFILE_DEBUG": "1",
                            "KDI1_BOARD_REV_D": rev,
                            "SAFETY_CTRL_BOARD_REV_D": rev}
                    if cfg == "target" and mac:
                        defs[mac] = "1"
                    if cfg == "freertos":
                        base, opt = mac
                        if base and not str(base).startswith("<"):
                            defs[base] = "1"
                        defs[opt] = "1"
                    out = conditional_preprocessed(src, defs)
                    if not fallback_noted:
                        first = next((l for l in errtxt.splitlines() if "error:" in l), "preprocess failed")
                        print("bounded loops: gcc -E failed (%s); using source conditionals so target-only blocks are still scanned" % first.strip())
                        fallback_noted = True
                for ln in loops_in_preprocessed(out, os.path.basename(rel)):
                    loops.add((rel, ln))
    entries = doc_entries(doc)
    print("bounded loops found: %d" % len(loops))
    for rel, ln in sorted(loops):
        print("  loop %s:%d" % (rel, ln))
    missing = sorted(loops - entries)
    stale = sorted(e for e in entries if e not in loops)
    for rel, ln in missing:
        print("FAIL bounded loops: missing entry %s:%d" % (rel, ln))
        fails += 1
    for rel, ln in stale:
        print("FAIL bounded loops: stale entry %s:%d" % (rel, ln))
        fails += 1
    if fails == 0:
        print("PASS bounded loops: every production loop has a matching docs/bounded_loops.md entry")
        return 0
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
