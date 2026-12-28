# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Unaligned integer transfers, including words moved on behalf of VFP."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

cc, assembler, ld, directory = sys.argv[1:]
work = Path(directory)
work.mkdir(exist_ok=True, parents=True)
source = Path(__file__).parent
qemu = shutil.which("qemu-arm") or shutil.which("qemu-arm-static")
if not qemu:
    sys.exit(77)


def run(*args):
    subprocess.run(args, check=True, timeout=120)


def check(arch, cpu, thumb, flags, enabled):
    target = ("-target", arch + "-none-eabi")
    start = source / "start.s"
    if arch.startswith("thumb"):
        start = work / "start.s"
        start.write_text(".thumb\n.global _start\n.thumb_func\n_start: bl test_main\nmovs r7,#1\nsvc #0\n")
    run(assembler, *target, start, "-o", work / "start.o")
    obj = work / "test.o"
    run(cc, *target, *thumb, *flags, "-O2", "-fcheck-machine-writes", "-save-temps",
        "-c", source / "unaligned.x", "-o", obj)
    run(ld, work / "start.o", obj, "-o", work / "app")
    run(qemu, "-cpu", cpu, work / "app")
    text = obj.with_suffix(".s").read_text()

    def ops(name):
        body = text.split("\n" + name + ":")[1].split(".size")[0]
        return re.findall(r"^\s*([a-z][a-z0-9]*)\b", body, re.M)

    for name, op, swap in (("big_word", "ldr", "rev"), ("big_half", "ldrh", "rev16")):
        assert (op in ops(name)) == enabled and (swap in ops(name)) == enabled, (name, ops(name))
    assert enabled or "ldrb" in ops("block_copy")
    if enabled:
        assert "ldr" in ops("block_copy") and "str" in ops("block_copy")
        assert "ldr" in ops("transfer") and "str" in ops("transfer")
        assert not any(op.startswith(("ldm", "stm", "ldrd", "strd", "vldr", "vstr"))
                       for op in ops("transfer"))


for arch, cpu in (("arm", "arm926"), ("armv5te", "arm926"),
                  ("armv6k", "arm11mpcore"), ("armv7", "cortex-a9")):
    for thumb in ((), ("-mthumb",)):
        modern = arch in ("armv6k", "armv7")
        check(arch, cpu, thumb, (), modern)
        if modern:
            check(arch, cpu, thumb, ("-mno-unaligned-access",), False)

for arch, cpu in (("thumbv6m", "cortex-m0"), ("thumbv7m", "cortex-m3"), ("thumbv7em", "cortex-m4")):
    flags = ("-mfpv4-sp-d16",) if cpu == "cortex-m4" else ()
    check(arch, cpu, (), flags, cpu != "cortex-m0")
    if cpu != "cortex-m0":
        check(arch, cpu, (), (*flags, "-mno-unaligned-access"), False)
