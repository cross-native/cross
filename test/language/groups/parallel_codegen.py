# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import subprocess
import sys
from pathlib import Path


cc, target, work = sys.argv[1:]
work = Path(work)
work.mkdir(parents=True, exist_ok=True)
source = Path(__file__).resolve().with_suffix(".x")
target_flags = ["-mprofile=vr4300-o32"] if target == "mips" else [
    "-target", {"aarch64": "aarch64-none-elf", "x86_64": "x86_64-unknown-linux-gnu"}[target]
]


def compile(flags, output):
    result = subprocess.run(
        [cc, *target_flags, "-O2", "-fno-eval-calls", *flags, "-o", output],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=False,
    )
    if result.returncode:
        raise SystemExit(result.stderr.decode(errors="replace"))
    return result.stderr


# Functions in a shared section draw on their unit's literal pool in source
# order, while the rest of the group is emitted in parallel.
units = []
for unit, offset in (("left", 1), ("right", 2)):
    units.append(work / f"{unit}.x")
    units[-1].write_text(
        f'[[noinline, section(".text_shared")]] global f64 {unit}_scale(in f64 x) {{ return x * 1.1f64; }}\n'
        f'[[noinline]] global f64 {unit}_plain(in f64 x) {{ return x - 2.2f64; }}\n'
        f'[[noinline, section(".text_shared")]] global u32 {unit}_count(in u32 x) {{ return x + 9u32; }}\n'
        f'[[noinline, section(".text_shared")]] global f64 {unit}_shift(in f64 x) {{ return x + 1.1f64 + {offset}.3f64; }}\n')

for name, flags in {
    "functions": ["-ffunction-sections", source],
    "debug": ["-g", f"code={source}"],
    "sections": ["-Os", "-ffunction-sections", *units],
}.items():
    output = work / (name + ".o")
    common = ["-c", "-save-temps", "--print-call-interfaces", *flags]
    diagnostics = compile([*common, "-j", "1"], output)
    assembly = output.with_suffix(".s").read_bytes()
    obj = output.read_bytes()
    if name == "sections" and target == "mips":
        # Each unit's shift reuses its scale's pooled constant.
        assert assembly.count(b"%hi(.Lcross.mips.0_0.float.0)") == 2, assembly
        assert assembly.count(b"%hi(.Lcross.mips.1_0.float.0)") == 2, assembly
    for jobs in (["-j2"], ["-j8"], ["-j", "0"], ["-j"]):
        assert compile([*common, *jobs], output) == diagnostics, jobs
        assert output.with_suffix(".s").read_bytes() == assembly, jobs
        assert output.read_bytes() == obj, jobs


def write(name, text):
    path = work / (name + ".x")
    path.write_text(text)
    return path


first = write("first", "global i32 first() { return 0; }\n")
write("types", "struct Box { i32 item; };\ntypedef struct { i32 item; } Parcel;\n")
left = write("left", '#include "types.x"\nglobal Parcel left(in struct Box box) {\n'
                     '    Parcel p = { box.item }; return p;\n}\n')
named = write("named", "struct Box { i32 item; };\n"
                       "global i32 named(in struct Box box) { return box.item; }\n")
right = write("right", '#include "types.x"\nglobal i32 right(in Parcel p) { return p.item; }\n')
callbacks = write("callbacks", "typedef i32 (*handler)(in i32);\n"
                               "static i32 local_handler(in i32 value) { return value; }\n"
                               "global handler first_handler() { return &local_handler; }\n"
                               "global handler second_handler() { return &local_handler; }\n")
conflict = write("conflict", "struct Box { i64 item; };\n")
error = write("error", "#error broken input\n")
later = write("later", "#define F(a, b) a + b\nglobal i32 later() { return F(1); }\n")
output = work / "group.s"
deps = output.with_suffix(".d")


def group(inputs, jobs):
    output.unlink(missing_ok=True)
    deps.unlink(missing_ok=True)
    result = subprocess.run(
        [cc, *target_flags, "-S", "-O2", "-MMD", "-MF", deps, "-o", output,
         "--print-inlining", "--print-call-interfaces", *jobs, *inputs],
        capture_output=True, check=False,
    )
    files = tuple(path.read_bytes() if path.exists() else None for path in (output, deps))
    return result.returncode, result.stdout, result.stderr, files


for inputs, expected in [
    ([first, left, named, right, callbacks], None),
    ([first, left, conflict, right], b"defined differently"),
    ([first, error, later], b"broken input"),
]:
    serial = group(inputs, ["-j1"])
    if expected is None:
        assert serial[0] == 0, serial[2]
    else:
        assert serial[0] != 0 and expected in serial[2], serial[2]
    for jobs in (["-j2"], ["-j8"], ["-j"]):
        assert group(inputs, jobs) == serial, (inputs, jobs)

# A named group lists its sections in the order of its assembly, also when the
# compiler tries two forms of some functions before it writes any.
loads = source.parents[2] / "middle/load_pre.x"
for jobs in ("-j1", "-j2", "-j8"):
    compile(["-S", "-ffunction-sections", jobs, f"code={loads}"], output)
    lines = output.read_text().splitlines()
    listed = [lines[at - 1] for at, line in enumerate(lines) if line.startswith(".Lcross.group.1.")]
    opened = [line for line in lines if line.startswith(".section ") and line.endswith(",unique,1")]
    assert listed and listed == list(dict.fromkeys(opened[len(listed):])), (jobs, listed)

# Function and statement diagnostics from different inputs retain source order.
decl = write("decl", "[[noreturn]] void halt(out u32 declared);\n")
use = write("use", "void halt(out u32 inherited);\n"
                   "[[hot, cold]] void conflict_in_use() {}\n")
tail = write("tail", "global u32 bad_tail() { [[musttail]] return 1u32; }\n")
for flags in ([], ["-Werror"], ["-Werror", "-Wfatal-errors"]):
    inputs = [decl, use, tail]
    serial = group(inputs, ["-j1", *flags])
    assert serial[0] != 0 and b"output of parameter 'declared'" in serial[2], serial
    if "-Wfatal-errors" in flags:
        assert b"output of parameter 'inherited'" not in serial[2], serial
    else:
        ordered = (b"output of parameter 'declared'", b"output of parameter 'inherited'",
                   b"both hot and cold", b"musttail requires")
        positions = [serial[2].index(message) for message in ordered]
        assert positions == sorted(positions), serial
    for jobs in ("-j2", "-j8"):
        assert group(inputs, [jobs, *flags]) == serial, (jobs, flags)
