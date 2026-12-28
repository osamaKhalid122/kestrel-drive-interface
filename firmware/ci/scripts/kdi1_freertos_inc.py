#!/usr/bin/env python3
"""Resolve and validate KDI1_FREERTOS_INC for the TARGET+USE_FREERTOS analysis config.

KDI1_FREERTOS_INC is the vendored FreeRTOS kernel root (the directory that
contains include/ and portable/GCC/ARM_CM4_MPU). If unset, the gate resolves it
from the repo layout: <kdi1>/platform/third_party/freertos, else a platform
delta under <kdi1>/_wip/platform_*/third_party/freertos.

Required, fail closed if any is missing:
  <kernel>/include/FreeRTOS.h
  <kernel>/include/task.h
  <kernel>/portable/GCC/ARM_CM4_MPU/portmacro.h
  WP1 FreeRTOSConfig.h next to the kernel tree (platform include/)

Version is confirmed from tskKERNEL_VERSION_NUMBER in task.h, which must be
V11.3.3. A comment that says V11.3.3 is not accepted as confirmation.

Usage: kdi1_freertos_inc.py <wp-root>
Prints include flags on success. Exit 0 ok, 1 fail closed.
"""
import os
import re
import sys


def kdi1_root_from_wp(wp_root):
    p = os.path.realpath(wp_root)
    if os.path.basename(os.path.dirname(p)) == "_wip":
        return os.path.dirname(os.path.dirname(p))
    return os.path.dirname(p)


def candidates(kdi1):
    out = []
    frozen = os.path.join(kdi1, "platform", "third_party", "freertos")
    out.append(frozen)
    wip = os.path.join(kdi1, "_wip")
    if os.path.isdir(wip):
        for name in sorted(os.listdir(wip)):
            if name.startswith("platform"):
                out.append(os.path.join(wip, name, "third_party", "freertos"))
    return out


def config_for_kernel(kernel):
    # kernel = <platform tree>/third_party/freertos
    tree = os.path.dirname(os.path.dirname(os.path.realpath(kernel)))
    return os.path.join(tree, "include", "FreeRTOSConfig.h")


def kernel_version(task_h):
    text = open(task_h, encoding="utf-8", errors="replace").read()
    m = re.search(r'#\s*define\s+tskKERNEL_VERSION_NUMBER\s+"([^"]+)"', text)
    if not m:
        return None
    return m.group(1)


def resolve(wp_root):
    env = os.environ.get("KDI1_FREERTOS_INC")
    kdi1 = kdi1_root_from_wp(wp_root)
    if env is not None and env.strip() == "":
        return None, "FAIL KDI1_FREERTOS_INC: variable is set but empty"
    if env:
        kernel = os.path.realpath(env)
        source = "environment"
    else:
        kernel = None
        source = "repo layout"
        tried = candidates(kdi1)
        incomplete = []
        for c in tried:
            if not os.path.isdir(c):
                continue
            if os.path.isfile(os.path.join(c, "include", "FreeRTOS.h")) and os.path.isfile(os.path.join(c, "include", "task.h")):
                kernel = os.path.realpath(c)
                break
            incomplete.append(os.path.realpath(c))
        if kernel is None and incomplete:
            kernel = incomplete[0]
        if kernel is None:
            return None, ("FAIL KDI1_FREERTOS_INC: not set and no vendored kernel under "
                          "platform/third_party/freertos or _wip/platform_*/third_party/freertos")
    if not os.path.isdir(kernel):
        return None, "FAIL KDI1_FREERTOS_INC: %s is not a directory (%s)" % (kernel, source)
    missing = []
    need = [
        os.path.join(kernel, "include", "FreeRTOS.h"),
        os.path.join(kernel, "include", "task.h"),
        os.path.join(kernel, "portable", "GCC", "ARM_CM4_MPU", "portmacro.h"),
    ]
    cfg = config_for_kernel(kernel)
    need.append(cfg)
    for p in need:
        if not os.path.isfile(p):
            missing.append(p)
    if missing:
        return None, "FAIL KDI1_FREERTOS_INC: missing required path: " + "; ".join(missing)
    ver = kernel_version(os.path.join(kernel, "include", "task.h"))
    if ver is None:
        return None, "FAIL KDI1_FREERTOS_INC: tskKERNEL_VERSION_NUMBER not found in task.h"
    if ver != "V11.3.3":
        return None, "FAIL KDI1_FREERTOS_INC: tskKERNEL_VERSION_NUMBER is %s, expected V11.3.3" % ver
    incs = [
        os.path.join(kernel, "include"),
        os.path.join(kernel, "portable", "GCC", "ARM_CM4_MPU"),
        os.path.dirname(cfg),
    ]
    return {"kernel": kernel, "config": cfg, "version": ver, "includes": incs, "source": source}, None


def main(argv):
    if len(argv) != 2:
        print("usage: kdi1_freertos_inc.py <wp-root>")
        return 2
    info, err = resolve(argv[1])
    if err:
        print(err)
        return 1
    print("KDI1_FREERTOS_INC: %s (%s)" % (info["kernel"], info["source"]))
    print("FreeRTOSConfig.h: %s" % info["config"])
    print("tskKERNEL_VERSION_NUMBER: %s" % info["version"])
    for d in info["includes"]:
        print("-I" + d)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
