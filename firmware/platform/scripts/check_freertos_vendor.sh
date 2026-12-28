#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd -P -- "$(dirname -- "$0")/.." && pwd -P)"
FR_DIR="${1:-$ROOT_DIR/third_party/freertos}"
SELF_TEST=0
if [ "${1:-}" = "--self-test" ]; then
    FR_DIR="$ROOT_DIR/third_party/freertos"
    SELF_TEST=1
elif [ "${2:-}" = "--self-test" ]; then
    SELF_TEST=1
fi

verify_vendor_tree() {
    local dir="$1"
    local vmd="$dir/VENDOR.md"
    if [ ! -f "$vmd" ]; then
        echo "FAIL: Missing VENDOR.md in $dir" >&2
        return 1
    fi
    python3 - "$dir" "$vmd" << 'PYEOF'
import hashlib, os, re, sys

fr_dir, vmd_path = sys.argv[1], sys.argv[2]
text = open(vmd_path).read()
m = re.search(r"```sha256\n(.*?)\n```", text, re.S)
if not m:
    print("FAIL: No sha256 manifest block found in VENDOR.md", file=sys.stderr)
    sys.exit(1)

expected = {}
for line in m.group(1).splitlines():
    line = line.strip()
    if not line:
        continue
    parts = line.split()
    if len(parts) != 2 or not re.fullmatch(r"[0-9a-f]{64}", parts[0]):
        print(f"FAIL: Malformed manifest line: {line}", file=sys.stderr)
        sys.exit(1)
    expected[parts[1]] = parts[0]

# Collect actual files on disk (excluding VENDOR.md and SHA256SUMS metadata)
actual = set()
for root, _, files in os.walk(fr_dir):
    for fn in files:
        rel = os.path.relpath(os.path.join(root, fn), fr_dir).replace(os.sep, "/")
        if rel in ("VENDOR.md", "SHA256SUMS"):
            continue
        actual.add(rel)

missing = sorted(set(expected.keys()) - actual)
extra   = sorted(actual - set(expected.keys()))
drift   = []
for rel, exp_sha in sorted(expected.items()):
    if rel not in actual:
        continue
    h = hashlib.sha256(open(os.path.join(fr_dir, rel), "rb").read()).hexdigest()
    if h != exp_sha:
        drift.append((rel, exp_sha, h))

if missing or extra or drift:
    for r in missing:
        print(f"FAIL [MISSING]: {r}", file=sys.stderr)
    for r in extra:
        print(f"FAIL [EXTRA]: {r}", file=sys.stderr)
    for r, e, g in drift:
        print(f"FAIL [DRIFT]: {r} expected={e} got={g}", file=sys.stderr)
    sys.exit(1)

print(f"PASS [FREERTOS VENDOR]: {len(expected)}/{len(expected)} files verified against VENDOR.md (0 drift, 0 missing, 0 extra).")
PYEOF
}

verify_vendor_tree "$FR_DIR"

if [ "$SELF_TEST" -eq 1 ]; then
    TMP_NEG="$(mktemp -d)"
    trap 'rm -rf "$TMP_NEG"' EXIT
    cp -r "$FR_DIR" "$TMP_NEG/freertos"
    chmod -R u+w "$TMP_NEG/freertos"
    # Flip 1 byte in tasks.c
    python3 -c 'import sys; p=sys.argv[1]; b=bytearray(open(p,"rb").read()); b[0]^=0x01; open(p,"wb").write(b)' "$TMP_NEG/freertos/tasks.c"
    if verify_vendor_tree "$TMP_NEG/freertos" 2>/dev/null; then
        echo "FAIL [FREERTOS VENDOR NEG]: 1-byte modification to tasks.c unexpectedly passed!" >&2
        exit 1
    fi
    echo "PASS [FREERTOS VENDOR NEG]: 1-byte modification to tasks.c rejected as expected."
fi
