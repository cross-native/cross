# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Read a computed entry value from a live caller register or stack slot."""
from pathlib import Path
import os
import re
import shlex
import shutil
import signal
import subprocess
import sys

cc, arch, directory = sys.argv[1:]
work = Path(directory)
work.mkdir(parents=True, exist_ok=True)
source = Path(__file__).with_suffix(".x")
driver = source.with_name("debug_info_call_values_driver.c")
tests = source.parents[2]
dump, gdb = map(shutil.which, ("llvm-dwarfdump", "gdb" if arch == "x86_64" else "gdb-multiarch"))
c_compiler = shutil.which("cc" if arch == "x86_64" else "clang")
if not all((dump, gdb, c_compiler)):
    sys.exit(77)

triple, abi, cpu = {
    "x86_64": ("x86_64-unknown-linux-gnu", "sysv_abi", []),
    "aarch64": ("aarch64-none-elf", "aapcs64", []),
    "mips": ("mips-unknown-elf", "o32", ["-march=mips32r2"]),
}[arch]


def run(*args):
    return subprocess.check_output(args, text=True, timeout=90)


harness = work / "driver.o"
startup = work / "start.o"
if arch == "x86_64":
    run(c_compiler, "-g", "-DHOST", "-c", driver, "-o", harness)
else:
    qemu, lld, mc = map(shutil.which, ("qemu-system-" + arch, "ld.lld", "llvm-mc"))
    if not all((qemu, lld, mc)):
        sys.exit(77)
    if arch == "mips":
        start = source.with_name("debug_info_gdb_start32.s")
        mc_flags = ["--mcpu=mips1", "--mattr=+noabicalls"]
        c_flags = ["-mno-abicalls", "-fno-pic", "-fno-pie", "-G0"]
        link = ["-m", "elf32btsmip", "-T", tests / "target/mips/bare.ld"]
        machine = ["-M", "malta", "-cpu", "24Kf", "-m", "64M", "-bios", "none", "-no-reboot"]
    else:
        start = tests / "target/aarch64/codegen/start.s"
        mc_flags = ["-I", start.parent]
        c_flags = []
        link = ["-T", start.with_name("bare.ld")]
        machine = ["-M", "virt", "-cpu", "cortex-a57", "-m", "128M", "-semihosting"]
    run(mc, "--filetype=obj", "--triple=" + triple, *mc_flags, start, "-o", startup)
    run(c_compiler, "-target", triple, *c_flags, "-ffreestanding", "-g", "-c", driver, "-o", harness)

callee = work / "callee.o"
options = ["-target", triple, "-mabi=" + abi, *cpu,
           "-O2", "-g", "-fno-eval-calls", "-fno-ipa-ra", "-c"]
run(cc, *options, source.with_name("debug_info_call_values_callee.x"), "-o", callee)
run(dump, "--verify", callee)
for mode in ("register", "frame"):
    obj = work / f"{mode}.o"
    image = work / f"{mode}.elf"
    ra = ["-fno-register-allocation"] if mode == "frame" else []
    run(cc, *options, *ra, source, "-o", obj)
    run(dump, "--verify", obj)
    info = run(dump, "--debug-info", obj)
    for op in ("DW_OP_xor", "DW_OP_mul"):
        expression, = [line for line in info.splitlines() if "DW_AT_call_value" in line and op in line]
        leaf = "DW_OP_deref_size" if mode == "frame" else "DW_OP_bregx"
        assert expression.count(leaf) == 2, expression
    assert "DW_OP_consts -1234, DW_OP_stack_value" in info, info

    if arch == "x86_64":
        run(c_compiler, "-no-pie", harness, obj, callee, "-o", image)
        assert run(image).strip() == "outputs 12 413 0 58"
        start_command = "run"
        connect = []
    else:
        run(lld, *link, startup, harness, obj, callee, "-o", image)
        emulator = shlex.join((qemu, *machine, "-display", "none", "-monitor", "none",
                              "-serial", "none", "-kernel", str(image), "-S", "-gdb", "stdio"))
        connect = [f"target remote | exec {emulator}"]
        start_command = "continue"

    commands = ["set confirm off", "set debuginfod enabled off", *connect, "break noise", start_command,
                "up", "print input@entry", "print observed", "up", "print literal",
                "continue", "up", "print input@entry", "print observed", "kill"]
    with subprocess.Popen([gdb, "-batch", "-nx", image,
                          *(arg for command in commands for arg in ("-ex", command))],
                         text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         start_new_session=True) as process:
        try:
            output, _ = process.communicate(timeout=45)
        finally:
            try:
                os.killpg(process.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
    print(mode, output, flush=True)
    values = list(map(int, re.findall(r"^\$\d+ = (-?\d+)$", output, re.M)))
    assert values == [12, 12, -1234, 413, 413], output
