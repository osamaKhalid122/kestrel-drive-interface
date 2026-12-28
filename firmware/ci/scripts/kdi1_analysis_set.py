#!/usr/bin/env python3
"""Kestrel Drive Interface (KDI-1) - WP8 shared gate: analysis-set coverage.

Lead ruling ask-lbvb27. Every production .c named by the WP CMakeLists.txt must
appear in the cppcheck/MISRA invocation and in the clang-tidy invocation of
scripts/build_host.sh. The production set comes from CMake, not from the
hand-kept source arrays in build_host.sh.

Production .c: a src/*.c path listed in CMakeLists.txt, excluding src/stubs.
Target-only sources added with target_sources (for example drv_adc_hw_target.c)
and startup sources added by add_executable are included when they are under src/.

Usage: kdi1_analysis_set.py <root>
Exit: 0 pass, 1 fail.
"""
import os
import re
import sys


def strip_comment(line):
    out = []
    quote = None
    for ch in line:
        if quote:
            out.append(ch)
            if ch == quote:
                quote = None
            continue
        if ch in "'\"":
            quote = ch
            out.append(ch)
            continue
        if ch == "#":
            break
        out.append(ch)
    return "".join(out)


def cmake_production(root):
    path = os.path.join(root, "CMakeLists.txt")
    if not os.path.isfile(path):
        return None, "CMakeLists.txt missing; cannot derive the production source list"
    found = []
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            line = strip_comment(line)
            for tok in re.findall(r"[A-Za-z0-9_./+-]+\.c", line):
                tok = tok.lstrip("./")
                if not tok.startswith("src/"):
                    continue
                if tok.startswith("src/stubs/") or "/stubs/" in tok:
                    continue
                if tok not in found:
                    found.append(tok)
    return found, None


def join_continuations(text):
    return re.sub(r"\\\n", " ", text)


def parse_arrays(text):
    arrays = {}
    for m in re.finditer(r"(?m)^[ \t]*([A-Za-z_][A-Za-z0-9_]*)=\((.*?)\)", text, re.S):
        arrays[m.group(1)] = m.group(2)
    return arrays


def expand_sources(fragment, arrays, root, seen=None):
    if seen is None:
        seen = set()
    out = []
    # array expansions
    for name in re.findall(r"\$\{([A-Za-z_][A-Za-z0-9_]*)\[@\]\}", fragment):
        if name in seen or name not in arrays:
            continue
        seen.add(name)
        out.extend(expand_sources(arrays[name], arrays, root, seen))
    for tok in re.findall(r"[^\s]+", fragment):
        if "[@]" in tok:
            continue
        tok = tok.strip("\"'")
        tok = tok.replace("${ROOT_DIR}/", "").replace("$ROOT_DIR/", "")
        tok = tok.replace("${ROOT_DIR}", "").replace("$ROOT_DIR", "")
        if tok.endswith(".c"):
            tok = tok.lstrip("./")
            if tok not in out:
                out.append(tok)
    return out


def command_chunks(text, tool):
    chunks = []
    lines = text.splitlines()
    i = 0
    while i < len(lines):
        line = lines[i]
        if re.search(r"(^|[\s\"'/])" + re.escape(tool) + r"(\s|$)", line) and not line.strip().startswith("#") and not line.strip().startswith("echo"):
            buf = [line]
            while buf[-1].rstrip().endswith("\\") and i + 1 < len(lines):
                i += 1
                buf.append(lines[i])
            chunks.append("\n".join(buf))
        i += 1
    return chunks


def analysis_set(root, tool):
    script = os.path.join(root, "scripts", "build_host.sh")
    if not os.path.isfile(script):
        return None, "scripts/build_host.sh missing; cannot read the %s invocation" % tool
    text = join_continuations(open(script, encoding="utf-8", errors="replace").read())
    arrays = parse_arrays(text)
    chunks = command_chunks(text, tool)
    if not chunks:
        return None, "no %s invocation in scripts/build_host.sh" % tool
    files = []
    for chunk in chunks:
        # clang-tidy: sources are before the -- separator when present
        body = chunk
        if tool == "clang-tidy" and " -- " in body:
            body = body.split(" -- ", 1)[0]
        for src in expand_sources(body, arrays, root):
            if src not in files:
                files.append(src)
        # Loop form: for s in "${SRCS[@]}"; do clang-tidy ... "${ROOT_DIR}/${s}"
        if re.search(r"\$\{?s\}?", body):
            for m in re.finditer(r"for\s+s\s+in\s+\"?\$\{([A-Za-z_][A-Za-z0-9_]*)\[@\]\}", text):
                for src in expand_sources("${" + m.group(1) + "[@]}", arrays, root):
                    if src not in files:
                        files.append(src)
    return files, None


def main(argv):
    if len(argv) != 2:
        print("usage: kdi1_analysis_set.py <root>")
        return 2
    root = os.path.realpath(argv[1])
    prod, err = cmake_production(root)
    if err:
        print("FAIL analysis set: " + err)
        return 1
    print("analysis production set (CMake): " + (" ".join(prod) if prod else "(none)"))
    if not prod:
        print("FAIL analysis set: CMakeLists.txt lists no production src/*.c")
        return 1
    fails = 0
    for tool, label in (("cppcheck", "cppcheck/MISRA"), ("clang-tidy", "clang-tidy")):
        got, err = analysis_set(root, tool)
        if err:
            print("FAIL analysis set: " + err)
            fails += 1
            continue
        print("analysis %s set: %s" % (label, " ".join(got) if got else "(none)"))
        missing = [p for p in prod if p not in got and os.path.basename(p) not in [os.path.basename(g) for g in got]]
        # compare by relative path when possible, else basename
        missing = []
        got_norm = set()
        for g in got:
            got_norm.add(g)
            got_norm.add(os.path.basename(g))
        for p in prod:
            if p not in got_norm and os.path.basename(p) not in got_norm:
                missing.append(p)
        if missing:
            print("FAIL analysis set: production .c missing from %s set: %s" % (label, " ".join(missing)))
            fails += 1
        else:
            print("PASS analysis set: every CMake production .c is in the %s set" % label)
    if check_matrix(root) != 0:
        fails += 1
    return 1 if fails else 0




# ---------------------------------------------------------------------------
# Lead ruling ask-efbljo (WP4-L-03): every production TU must be analysed by
# cppcheck/MISRA and by clang-tidy in every configuration CMake builds it in
# (host, and each target configuration), for REV_D 0 and REV_D 1.
# ---------------------------------------------------------------------------

def _cmake_lines(root):
    path = os.path.join(root, "CMakeLists.txt")
    raw = open(path, encoding="utf-8", errors="replace").read()
    # join lines inside parentheses so multi-line commands are one logical line
    logical = []
    buf = ""
    depth = 0
    for line in raw.splitlines():
        line = strip_comment(line)
        buf = (buf + " " + line).strip() if buf else line
        depth += line.count("(") - line.count(")")
        if depth <= 0:
            logical.append(buf)
            buf = ""
            depth = 0
    if buf:
        logical.append(buf)
    return logical


def _branch_kind(cond, in_else):
    c = cond.strip()
    negated = c.startswith("NOT ")
    targetish = ("CMAKE_CROSSCOMPILING" in c) or ("TARGET_" in c)
    if not targetish:
        return "other"
    is_target = not negated
    if in_else:
        is_target = not is_target
    return "target" if is_target else "host"


def cmake_matrix(root):
    """Return (sources, target_macros, rev_required, error).

    sources: {relpath: set of configs} where configs are 'host' and/or 'target'.
    target_macros: TARGET_* macros this WP's CMake declares for its target build.
    """
    lines = _cmake_lines(root)
    stack = []  # branch kinds currently active
    occ = {}
    macros = []
    rev_required = False
    wp = os.path.basename(root.rstrip(os.sep)).upper()
    for known in ("SAFETY_CTRL", "PLATFORM", "CAN_INV", "VBAT", "ETH_NET", "SERVICE", "SUPERVISION"):
        if wp == known or wp.startswith(known + "_"):
            wp = known
            break
    for line in lines:
        s = line.strip()
        if "REV_D" in s:
            rev_required = True
        m = re.match(r"if\s*\((.*)\)\s*$", s)
        if m:
            stack.append(_branch_kind(m.group(1), False))
            continue
        m = re.match(r"elseif\s*\((.*)\)\s*$", s)
        if m and stack:
            stack[-1] = _branch_kind(m.group(1), False)
            continue
        if re.match(r"else\s*\(\s*\)\s*$", s) and stack:
            if stack[-1] == "target":
                stack[-1] = "host"
            elif stack[-1] == "host":
                stack[-1] = "target"
            continue
        if re.match(r"endif\s*\(\s*\)\s*$", s):
            if stack:
                stack.pop()
            continue
        for mac in re.findall(r"\b([A-Z][A-Z0-9_]*_TARGET_[A-Z0-9_]+)\b", s):
            if mac not in macros:
                macros.append(mac)
        if not re.match(r"(add_library|add_executable|target_sources|set)\s*\(", s):
            continue
        # test executables and vendored/stub sources are not production
        if re.match(r"add_executable\s*\(\s*test_", s):
            continue
        kind = "both"
        if "target" in stack:
            kind = "target"
        elif "host" in stack:
            kind = "host"
        for tok in re.findall(r"[A-Za-z0-9_./+-]+\.c", s):
            tok = tok.lstrip("./")
            if not tok.startswith("src/"):
                continue
            if tok.startswith("src/stubs/") or "/stubs/" in tok or "third_party/" in tok:
                continue
            occ.setdefault(tok, set()).add(kind)
    sources = {}
    for src, kinds in occ.items():
        cfgs = set()
        if "both" in kinds or "host" in kinds:
            cfgs.add("host")
        if "both" in kinds or "target" in kinds:
            cfgs.add("target")
        # A source listed only in the host branch is host-only; only in target branch, target-only.
        if kinds == {"host"}:
            cfgs = {"host"}
        if kinds == {"target"}:
            cfgs = {"target"}
        sources[src] = cfgs
    return sources, macros, rev_required, None



def freertos_options(root):
    """*_USE_FREERTOS names declared with option() in CMakeLists.txt, even if OFF."""
    path = os.path.join(root, "CMakeLists.txt")
    if not os.path.isfile(path):
        return []
    text = open(path, encoding="utf-8", errors="replace").read()
    found = []
    for m in re.finditer(r"option\s*\(\s*([A-Za-z][A-Za-z0-9_]*_USE_FREERTOS)\b", text):
        if m.group(1) not in found:
            found.append(m.group(1))
    return found


def target_macros_from_build(root, wp):
    script = os.path.join(root, "scripts", "build_host.sh")
    found = []
    if not os.path.isfile(script):
        return found
    text = open(script, encoding="utf-8", errors="replace").read()
    for mac in re.findall(r"-D([A-Z][A-Z0-9_]*_TARGET_[A-Z0-9_]+)", text):
        if mac.startswith(wp + "_") and mac not in found:
            found.append(mac)
    return found


def _rev_values_from_loops(lines, idx, body):
    """REV_D values that apply to the command at lines[idx]."""
    vals = set()
    lits = re.findall(r"REV_D=(?:\$\{)?[\"']?([01])",
                      body)
    # literal numeric assignments
    for m in re.finditer(r"REV_D=\$?\{?\"?([01])\b", body):
        vals.add(m.group(1))
    var_refs = re.findall(r"REV_D=\"?\$\{?([A-Za-z_][A-Za-z0-9_]*)", body)
    if not var_refs:
        return vals
    # walk upward, tracking enclosing for-loops
    depth = 0
    for j in range(idx - 1, -1, -1):
        ln = lines[j].strip()
        if ln == "done" or ln.startswith("done"):
            depth += 1
            continue
        m = re.match(r"for\s+([A-Za-z_][A-Za-z0-9_]*)\s+in\s+(.*?)(?:;\s*do)?\s*$", ln)
        if m:
            if depth > 0:
                depth -= 1
                continue
            var, items = m.group(1), m.group(2)
            if var in var_refs:
                for v in re.findall(r"\b([01])\b", items):
                    vals.add(v)
                # loop over an array such as "${REVS[@]}"
                am = re.search(r"\$\{([A-Za-z_][A-Za-z0-9_]*)\[@\]\}", items)
                if am:
                    vals |= _array_rev_values(lines, am.group(1))
            elif "${" in items or items.strip().startswith("$"):
                am = re.search(r"\$\{?([A-Za-z_][A-Za-z0-9_]*)", items)
                if am:
                    vals |= _array_rev_values(lines, am.group(1))
            continue
        # function definition boundary: look at call sites of the function
        if re.match(r"[A-Za-z_][A-Za-z0-9_]*\s*\(\s*\)\s*\{?\s*$", ln):
            fname = ln.split("(")[0].strip()
            for k, call in enumerate(lines):
                cm = re.match(re.escape(fname) + r"\s+([01])\s*$", call.strip())
                if cm:
                    vals.add(cm.group(1))
            break
    return vals


def _array_rev_values(lines, name):
    text = "\n".join(lines)
    vals = set()
    m = re.search(r"(?m)^\s*" + re.escape(name) + r"=\((.*?)\)", text, re.S)
    if not m:
        return vals
    body = m.group(1)
    # entries like "revC:0:0" or plain 0 1
    for ent in re.findall(r"\"([^\"]+)\"|'([^']+)'|(\S+)", body):
        tok = ent[0] or ent[1] or ent[2]
        parts = tok.split(":")
        if len(parts) >= 2 and parts[1] in ("0", "1"):
            vals.add(parts[1])
        elif tok in ("0", "1"):
            vals.add(tok)
    return vals


def analysis_runs(root, tool):
    script = os.path.join(root, "scripts", "build_host.sh")
    if not os.path.isfile(script):
        return None, "scripts/build_host.sh missing; cannot read the %s invocation" % tool
    text = join_continuations(open(script, encoding="utf-8", errors="replace").read())
    lines = text.splitlines()
    arrays = parse_arrays(text)
    runs = []
    for i, line in enumerate(lines):
        if not re.search(r"(^|[\s\"'/])" + re.escape(tool) + r"(\s|$)", line):
            continue
        if line.strip().startswith("#") or line.strip().startswith("echo"):
            continue
        body = line
        src_body = body
        def_body = body
        if tool == "clang-tidy" and " -- " in body:
            src_body, def_body = body.split(" -- ", 1)
        srcs = expand_sources(src_body, arrays, root)
        if re.search(r"\$\{?s\}?", src_body):
            for m in re.finditer(r"for\s+s\s+in\s+\"?\$\{([A-Za-z_][A-Za-z0-9_]*)\[@\]\}", text):
                for src in expand_sources("${" + m.group(1) + "[@]}", arrays, root):
                    if src not in srcs:
                        srcs.append(src)
        macros = set(re.findall(r"-D([A-Z][A-Z0-9_]*_TARGET_[A-Z0-9_]+)", def_body))
        macros |= set(re.findall(r"-D([A-Z][A-Z0-9_]*_USE_FREERTOS)", def_body))
        revs = _rev_values_from_loops(lines, i, def_body)
        runs.append({"srcs": srcs, "macros": macros, "revs": revs})
    if not runs:
        return None, "no %s invocation in scripts/build_host.sh" % tool
    return runs, None


def check_matrix(root):
    sources, macros, rev_required, err = cmake_matrix(root)
    if not sources:
        print("FAIL analysis matrix: CMakeLists.txt lists no production src/*.c")
        return 1
    wp = os.path.basename(root.rstrip(os.sep)).upper()
    for known in ("SAFETY_CTRL", "PLATFORM", "CAN_INV", "VBAT", "ETH_NET", "SERVICE", "SUPERVISION"):
        if wp == known or wp.startswith(known + "_"):
            wp = known
            break
    for mac in target_macros_from_build(root, wp):
        if mac not in macros:
            macros.append(mac)
    has_target = any("target" in c for c in sources.values())
    target_cfgs = list(macros)
    if has_target and not target_cfgs:
        target_cfgs = ["<cross-compiled target build>"]
    fr_opts = freertos_options(root)
    fr_inc_fail = False
    fr_cfgs = []
    if fr_opts:
        import kdi1_freertos_inc as frinc
        info, ferr = frinc.resolve(root)
        fr_inc_fail = False
        if ferr:
            print(ferr)
            print("FAIL analysis matrix: TARGET+USE_FREERTOS config cannot be analysed")
            fr_inc_fail = True
        else:
            print("KDI1_FREERTOS_INC: %s (%s); tskKERNEL_VERSION_NUMBER %s" % (info["kernel"], info["source"], info["version"]))
        bases = target_cfgs if target_cfgs else [None]
        for base in bases:
            for opt in fr_opts:
                fr_cfgs.append((base, opt))
    revs = ["0", "1"]
    fr_txt = ""
    if fr_cfgs:
        fr_txt = " + " + " ".join((b or "target") + "+" + o for b, o in fr_cfgs)
    print("analysis matrix configs: host" + ("" if not target_cfgs else " + " + " ".join(target_cfgs))
          + fr_txt
          + "; REV_D " + (",".join(revs) if rev_required else "(not a CMake axis)"))
    for src in sorted(sources):
        print("analysis matrix TU %s: %s" % (src, "+".join(sorted(sources[src]))))
    fails = 0
    for tool, label in (("cppcheck", "cppcheck/MISRA"), ("clang-tidy", "clang-tidy")):
        runs, err = analysis_runs(root, tool)
        if err:
            print("FAIL analysis matrix: " + err)
            fails += 1
            continue
        missing = []
        for src, cfgs in sorted(sources.items()):
            wanted = []
            if "host" in cfgs:
                wanted.append(("host", None))
            if "target" in cfgs:
                for mac in target_cfgs:
                    wanted.append(("target", mac))
                for base, opt in fr_cfgs:
                    wanted.append(("freertos", (base, opt)))
            for cfg, mac in wanted:
                for rev in revs:
                    ok = False
                    for run in runs:
                        names = set(run["srcs"]) | set(os.path.basename(s) for s in run["srcs"])
                        if src not in names and os.path.basename(src) not in names:
                            continue
                        if cfg == "host":
                            if any(m in run["macros"] for m in macros):
                                continue
                        elif cfg == "freertos":
                            base, opt = mac
                            if opt not in run["macros"]:
                                continue
                            if base and not str(base).startswith("<") and base not in run["macros"]:
                                continue
                        else:
                            if mac.startswith("<"):
                                pass  # no target macro exists; presence of the TU is the check
                            elif mac not in run["macros"]:
                                continue
                        if rev != "*" and rev not in run["revs"]:
                            continue
                        ok = True
                        break
                    if not ok:
                        if cfg == "host":
                            where = "host"
                        elif cfg == "freertos":
                            base, opt = mac
                            where = "target " + (base or "<cross-compiled target build>") + "+" + opt
                        else:
                            where = "target " + mac
                        revtxt = "" if rev == "*" else " REV_D=" + rev
                        missing.append("%s [%s%s]" % (src, where, revtxt))
        if missing:
            print("FAIL analysis matrix: production TU not analysed by %s in every build config: %s"
                  % (label, "; ".join(missing)))
            fails += 1
        else:
            print("PASS analysis matrix: every CMake production TU is in the %s set for every build config" % label)
    if fr_opts and fr_inc_fail:
        fails += 1
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
