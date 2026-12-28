#!/usr/bin/env python3
"""KDI-1 WP8: verify the contract pack and WP contract copies against the pinned manifest.

The pinned manifest (ci/contracts.manifest.sha256) lists sha256 and a path prefixed
"contracts/" for every file of the frozen contract pack. Re-pinning to a new
contract version is a single file swap of that manifest.

Checks:
  1. pack: every manifest entry exists in the Lead pack with the same sha256, and
     the pack has no file that the manifest does not list.
  2. copies: every file under <wp>/contracts/ whose basename is a manifest file
     (include/* or stubs/*) must have the manifest sha256. A contract-named file
     (osal.h, *_if.h, *_stub.c, contract_stubs.h) directly in <wp>/contracts/include
     or <wp>/contracts/stubs that the manifest does not list is stale.

Usage: check_contracts_manifest.py --manifest FILE --pack DIR [--wp-root DIR]
Exit: 0 pass, 1 mismatch, 2 usage/setup error.
"""
import argparse
import hashlib
import os
import sys

CONTRACT_SUFFIXES = ("_if.h", "_stub.c")
CONTRACT_NAMES = ("osal.h", "contract_stubs.h")


def sha256_of(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def load_manifest(path):
    entries = {}
    with open(path, "r", encoding="utf-8") as fh:
        for lineno, raw in enumerate(fh, 1):
            line = raw.rstrip("\n")
            if not line.strip() or line.lstrip().startswith("#"):
                continue
            parts = line.split(None, 1)
            if len(parts) != 2 or len(parts[0]) != 64:
                raise ValueError("manifest line %d malformed" % lineno)
            rel = parts[1].strip()
            if rel.startswith("contracts/"):
                rel = rel[len("contracts/"):]
            entries[rel] = parts[0].lower()
    return entries


def is_contract_named(base):
    return base in CONTRACT_NAMES or base.endswith(CONTRACT_SUFFIXES)


def check_pack(manifest, pack):
    problems = []
    for rel, want in sorted(manifest.items()):
        p = os.path.join(pack, rel)
        if not os.path.isfile(p):
            problems.append("MISSING pack file: contracts/%s" % rel)
        elif sha256_of(p) != want:
            problems.append("DIFFERS from pinned manifest: contracts/%s" % rel)
    for root, _dirs, files in os.walk(pack):
        for f in files:
            rel = os.path.relpath(os.path.join(root, f), pack)
            if rel not in manifest:
                problems.append("NOT IN pinned manifest: contracts/%s" % rel)
    return problems


def check_copies(manifest, wp_root):
    results = []
    by_base = {}
    for rel, digest in manifest.items():
        top = rel.split("/", 1)[0]
        if top in ("include", "stubs"):
            by_base[os.path.basename(rel)] = (rel, digest)
    for wp in sorted(os.listdir(wp_root)):
        cdir = os.path.join(wp_root, wp, "contracts")
        if wp == "ci" or not os.path.isdir(cdir):
            continue
        compared = 0
        problems = []
        for root, _dirs, files in os.walk(cdir):
            for f in sorted(files):
                p = os.path.join(root, f)
                parent = os.path.basename(root)
                if f in by_base:
                    compared += 1
                    rel, digest = by_base[f]
                    if sha256_of(p) != digest:
                        problems.append("STALE %s: %s differs from pinned contracts/%s"
                                        % (wp, os.path.relpath(p, wp_root), rel))
                elif parent in ("include", "stubs") and is_contract_named(f):
                    problems.append("STALE %s: %s is not in the pinned manifest"
                                    % (wp, os.path.relpath(p, wp_root)))
        results.append((wp, compared, problems))
    return results


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--manifest", required=True)
    ap.add_argument("--pack", required=True)
    ap.add_argument("--wp-root")
    args = ap.parse_args(argv)
    try:
        manifest = load_manifest(args.manifest)
    except (OSError, ValueError) as exc:
        print("ERROR: %s" % exc, file=sys.stderr)
        return 2
    if not os.path.isdir(args.pack):
        print("ERROR: pack dir not found", file=sys.stderr)
        return 2
    failed = 0
    probs = check_pack(manifest, args.pack)
    if probs:
        failed = 1
        print("FAIL | contract pack vs pinned manifest | %d problem(s)" % len(probs))
        for p in probs:
            print("  " + p)
    else:
        print("PASS | contract pack vs pinned manifest | %d/%d files match" % (len(manifest), len(manifest)))
    if args.wp_root:
        for wp, compared, problems in check_copies(manifest, args.wp_root):
            if problems:
                failed = 1
                print("FAIL | %s contract copies | %d problem(s), %d compared" % (wp, len(problems), compared))
                for p in problems:
                    print("  " + p)
            elif compared == 0:
                print("NOTE | %s contract copies | no pinned contract files copied" % wp)
            else:
                print("PASS | %s contract copies | %d/%d copies match pinned manifest" % (wp, compared, compared))
    return failed


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
