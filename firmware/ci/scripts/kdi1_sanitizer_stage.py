#!/usr/bin/env python3
"""Kestrel Drive Interface (KDI-1) - WP8 shared gate: mandatory ASan+UBSan stage.

Builds the WP host tests with
    -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer
in <root>/out_host/san (separate from the coverage build, which is not touched),
runs every test executable, and fails on any sanitizer report, non-zero exit,
build failure, or when no host test executable can be built.

Source discovery (no WP-specific lists):
  production : <root>/src/**/*.c except target-only *_target.c / *_stm32.c
  test/support: <root>/tests/**/*.c (unity included when a Unity test needs it)
  contract stubs: <root>/contracts/stubs/*.c, linked only on demand to resolve
                  undefined references, never when they would duplicate a symbol.
Every *.c under tests/ that defines main() is one test executable, linked with the
non-main test sources.

Exit: 0 pass, 1 fail.
"""
import glob
import os
import re
import shutil
import subprocess
import sys

SAN_FLAGS = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-fno-omit-frame-pointer"]
BASE_DEFS = [
    "-DBUILD_PROFILE_DEBUG",
    "-DKDI1_BOARD_REV_D=1", "-DSAFETY_CTRL_BOARD_REV_D=1", "-DKDI1_BOARD_REV_E=0",
]
INC_DIRS = [
    "include", "src", "src/stubs", "tests", "tests/stubs", "tests/fakes", "tests/unity",
    "contracts/include", "contracts/stubs", "contracts/frozen", "contracts/wp1",
    "contracts/wp2", "contracts/upstream",
]
SIBLING_WPS = ["safety_ctrl", "platform", "can_inv", "vbat", "eth_net", "service", "supervision"]
REPORT_RE = re.compile(r"ERROR: AddressSanitizer|AddressSanitizer:|runtime error:|LeakSanitizer")



def hook_defines(wp, root):
    """Declared TEST_HOOK_DEFINES for this WP.

    Same list as the RELEASE negative-compile stage:
    ci/hook_defines/<wp>.txt unioned with TEST_HOOK_DEFINES=(...) in
    <root>/scripts/build_host.sh.
    Returns (defines, error_message).
    """
    here = os.path.dirname(os.path.abspath(__file__))
    cfg = os.path.join(here, "..", "hook_defines", wp + ".txt")
    if not os.path.isfile(cfg):
        return [], "no hook-define declaration ci/hook_defines/%s.txt" % wp
    defines = []
    seen = set()

    def add(name):
        if name and name not in seen:
            seen.add(name)
            defines.append(name)

    with open(cfg, encoding="utf-8") as f:
        for line in f:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            add(line)
    bh = os.path.join(root, "scripts", "build_host.sh")
    if os.path.isfile(bh):
        with open(bh, encoding="utf-8", errors="replace") as f:
            for line in f:
                m = re.match(r"\s*TEST_HOOK_DEFINES=\(([^)]*)\)", line)
                if not m:
                    continue
                for tok in m.group(1).replace('"', "").split():
                    if re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", tok):
                        add(tok)
    if not defines:
        return [], "ci/hook_defines/%s.txt declares no hook define" % wp
    return defines, None

def defined_syms(obj):
    out = subprocess.run(["nm", obj], capture_output=True, text=True).stdout
    res = set()
    for line in out.splitlines():
        p = line.split()
        if len(p) == 3 and p[1] in "TDBRGSW":
            res.add(p[2])
        elif len(p) == 2 and p[0] == "C":
            res.add(p[1])
    return res


def has_main(obj):
    out = subprocess.run(["nm", obj], capture_output=True, text=True).stdout
    return any(len(l.split()) == 3 and l.split()[1] == "T" and l.split()[2] == "main"
               for l in out.splitlines())


def main(argv):
    if len(argv) != 3:
        print("usage: kdi1_sanitizer_stage.py <wp> <root>")
        return 1
    wp, root = argv[1], os.path.realpath(argv[2])
    hooks, herr = hook_defines(wp, root)
    if herr is not None:
        print("FAIL sanitizer stage: " + herr)
        return 1
    defs = BASE_DEFS + ["-D" + h for h in hooks]
    print("sanitizer hook defines: " + " ".join(hooks))
    san = os.path.join(root, "out_host", "san")
    shutil.rmtree(san, ignore_errors=True)
    os.makedirs(san)
    fails = 0

    incs = []
    for d in INC_DIRS:
        p = os.path.normpath(os.path.join(root, d))
        if os.path.isdir(p):
            incs += ["-I" + p]
    # Sibling WP includes come from the kdi1 root (directory containing ci/),
    # not from $root/.., so a nested WP such as _wip/platform_L26 still finds them.
    kdi1_root = os.environ.get("KDI1_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    kdi1_root = os.path.realpath(kdi1_root)
    for sib in SIBLING_WPS:
        p = os.path.join(kdi1_root, sib, "include")
        if os.path.isdir(p):
            incs += ["-I" + p]

    def rel(p):
        return os.path.relpath(p, root)

    prod = sorted(glob.glob(os.path.join(root, "src", "**", "*.c"), recursive=True))
    prod = [p for p in prod if not re.search(r"_(target|stm32)\.c$", p)]
    tests = sorted(glob.glob(os.path.join(root, "tests", "**", "*.c"), recursive=True))
    cstubs = sorted(glob.glob(os.path.join(root, "contracts", "stubs", "*.c")))
    unity = os.path.join(root, "tests", "unity", "unity.c")

    objs = {}  # path -> object
    for src in prod + tests + cstubs:
        obj = os.path.join(san, rel(src).replace(os.sep, "_").replace("..", "up") + ".o")
        cmd = ["gcc", "-std=c11", "-O1", "-g"] + SAN_FLAGS + defs + incs + ["-c", src, "-o", obj]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            if src in cstubs:
                continue  # contract stub not buildable in this WP: only used on demand
            first = next((l for l in r.stderr.splitlines() if "error:" in l), "compile failed")
            print("FAIL sanitizer build %s: %s" % (rel(src), first.strip()))
            fails += 1
            continue
        objs[src] = obj

    if fails:
        print("FAIL sanitizer %s: build errors" % wp)
        return 1

    test_mains = [s for s in tests if s in objs and os.path.basename(s) != "unity.c" and has_main(objs[s])]
    if not test_mains:
        print("FAIL sanitizer %s: no host test executable found (no tests/*.c defines main)" % wp)
        return 1

    support = [s for s in tests if s in objs and s not in test_mains and s != unity]
    base = [objs[s] for s in prod if s in objs] + [objs[s] for s in support]
    stub_objs = [objs[s] for s in cstubs if s in objs]

    ran = 0
    prod_objs = [objs[s] for s in prod if s in objs]
    support_objs = [objs[s] for s in support]
    prod_syms = set()
    for o in prod_objs:
        prod_syms |= defined_syms(o)
    # A test stub that redefines a production symbol is stale and is never linked.
    support_objs = [o for o in support_objs if not (defined_syms(o) & prod_syms)]
    pool = prod_objs + support_objs
    unity_o = unity_obj(unity, san, incs) if os.path.isfile(unity) else None
    for m in test_mains:
        name = os.path.splitext(os.path.basename(m))[0]
        exe = os.path.join(san, name)
        use_unity = unity_o is not None and "unity.h" in open(m, errors="replace").read()
        # Pull in only the objects needed to resolve symbols, starting from the test main.
        use = []
        added = []
        linked = False
        problem = ""
        for _ in range(len(pool) + len(stub_objs) + 3):
            link = ["gcc"] + SAN_FLAGS + use + [objs[m]] + ([unity_o] if use_unity else []) + ["-o", exe]
            r = subprocess.run(link, capture_output=True, text=True)
            if r.returncode == 0:
                linked = True
                break
            und = set(re.findall(r"undefined reference to `([^']+)'", r.stderr))
            defined_now = defined_syms(objs[m])
            for o in use:
                defined_now |= defined_syms(o)
            cand = [o for o in pool if o not in use and (defined_syms(o) & und)
                    and not (defined_syms(o) & defined_now)]
            if not cand:
                cand = [o for o in stub_objs if o not in use and (defined_syms(o) & und)
                        and not (defined_syms(o) & defined_now)]
                added += [os.path.basename(c) for c in cand]
            if not cand:
                problem = "; ".join(l.strip() for l in r.stderr.splitlines()
                                    if "undefined reference" in l or "multiple definition" in l)[:400]
                break
            use += cand
        if not linked:
            print("FAIL sanitizer link %s: %s" % (name, problem or "link failed"))
            fails += 1
            continue
        env = dict(os.environ)
        env["ASAN_OPTIONS"] = "halt_on_error=1:abort_on_error=0:detect_leaks=1"
        env["UBSAN_OPTIONS"] = "halt_on_error=1:print_stacktrace=1"
        try:
            rr = subprocess.run([exe], cwd=root, capture_output=True, text=True, env=env, timeout=600)
            rc = rr.returncode
            out = rr.stdout + rr.stderr
        except subprocess.TimeoutExpired:
            rc = 124
            out = "timeout"
        ran += 1
        with open(os.path.join(san, name + ".log"), "w") as fh:
            fh.write(out)
        reports = [l.strip() for l in out.splitlines() if REPORT_RE.search(l)]
        if rc != 0 or reports:
            fails += 1
            print("FAIL sanitizer %s: exit %d, %d sanitizer report line(s)" % (name, rc, len(reports)))
            shown = 0
            for l in out.splitlines():
                if REPORT_RE.search(l) or (re.search(r"#[0-9]+", l) and ".c:" in l and "libsanitizer" not in l) \
                        or "located" in l:
                    where = l.strip().replace(root + "/", "")
                    print("  " + where[:220])
                    shown += 1
                    if shown >= 8:
                        break
        else:
            summary = next((l.strip() for l in out.splitlines() if "Tests" in l and "Failures" in l), "exit 0")
            extra = (" (contract stubs: %s)" % ", ".join(added)) if added else ""
            print("PASS sanitizer %s: %s; no ASan/UBSan report%s" % (name, summary, extra))

    if ran == 0 and fails == 0:
        print("FAIL sanitizer %s: no test executable ran" % wp)
        fails += 1
    return 1 if fails else 0


_unity_cache = {}


def unity_obj(unity, san, incs):
    if unity in _unity_cache:
        return _unity_cache[unity]
    obj = os.path.join(san, "unity.o")
    r = subprocess.run(["gcc", "-std=c11", "-O1", "-g"] + SAN_FLAGS + ["-I" + os.path.dirname(unity), "-c", unity, "-o", obj],
                       capture_output=True, text=True)
    _unity_cache[unity] = obj if r.returncode == 0 else None
    return _unity_cache[unity]


if __name__ == "__main__":
    sys.exit(main(sys.argv))
