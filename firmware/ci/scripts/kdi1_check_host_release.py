import json, os, re, shlex, subprocess, sys
b, wp, hookfile = sys.argv[1:]
hooks = [l.strip() for l in open(hookfile) if l.strip() and not l.lstrip().startswith("#")]
cmds = json.load(open(os.path.join(b, "compile_commands.json")))
marker = "/CMakeFiles/kdi1_%s.dir/" % wp
prod = []
for c in cmds:
    args = c.get("arguments") or shlex.split(c["command"])
    out = c.get("output", "")
    if not out and "-o" in args:
        out = args[args.index("-o") + 1]
    if marker in "/" + out:
        prod.append(args)
bad = []
if not hooks:
    bad.append("no hook definitions declared")
if not prod:
    bad.append("no production compile commands")
for args in prod:
    joined = " ".join(args)
    if not re.search(r"(^|\s)-DBUILD_PROFILE_RELEASE(=1)?(\s|$)", joined):
        bad.append("production command without BUILD_PROFILE_RELEASE")
    for h in hooks:
        if re.search(r"(^|\s)-D\s*" + re.escape(h) + r"(=|\s|$)", joined):
            bad.append("production command defines " + h)
lib = os.path.join(b, "libkdi1_%s.a" % wp)
if not os.path.isfile(lib):
    bad.append("production library missing")
else:
    nm = subprocess.run(["nm", lib], capture_output=True, text=True)
    if nm.returncode != 0:
        bad.append("nm failed")
    elif re.search(r"_test_", nm.stdout):
        bad.append("hook symbol *_test_* present in RELEASE library")
for x in sorted(set(bad)):
    print("FAIL hooks-off host RELEASE: " + x)
if bad:
    sys.exit(1)
print("PASS hooks-off host RELEASE: %d production TU(s), BUILD_PROFILE_RELEASE, no hook defines, no hook symbols" % len(prod))
