# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check a short path around a guarded calculation, and direct dword stores."""
from pathlib import Path
import re
import subprocess
import sys

cc, cxx, output, abi = sys.argv[1:]
directory = Path(output)
directory.mkdir(parents=True, exist_ok=True)
args = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=" + abi,
        "-march=x86-64-v3", "-fno-eval-calls"]
layout_src = Path(__file__).with_name("guarded_loop_layout.x")
store_src = Path(__file__).with_name("low_dword_stores.x")

def machine_pass(source, flags, name):
    result = subprocess.run([*args, *flags, "-S", "--print-machine-after=" + name,
                             source, "-o", "-"], check=True, capture_output=True, text=True)
    return result.stderr

def function(dump, name):
    return dump.split("\nfunction " + name + "\n", 1)[1].split("\nfunction ", 1)[0]

def short_path_falls_through(body):
    blocks = re.split(r"(?m)^(bb\d+) ", body)
    order = blocks[1::2]
    blocks = dict(zip(order, blocks[2::2]))
    detour, = (code for code in blocks.values() if re.search(r"x86.sub.imm .*?, 112:u32", code))
    fork, = re.search(r"\bpreds (bb\d+) succs\b", detour.splitlines()[0]).groups()
    fork_code = blocks[fork].splitlines()[0]
    _, left, right = re.search(r"\bpreds (bb\d+) succs (bb\d+) (bb\d+)", fork_code).groups()
    next_code = blocks[order[order.index(fork) + 1]]
    return "x86.phi " in next_code and order[order.index(fork) + 1] in {left, right}

for extra, rotate in (([], True), (["-fno-cprop-registers"], False)):
    flags = ["-O3", "-fno-tree-loop-rotate", *extra]
    dump = machine_pass(layout_src, flags, "schedule-block-layout")
    assert short_path_falls_through(function(dump, "packet_sum")) == rotate, (abi, flags)

def continues_testing(body):
    blocks = re.split(r"(?m)^bb\d+ ", body)
    return bool(re.search(r"\bsuccs bb\d+ bb\d+", blocks[2].splitlines()[0]))

for level in ("-O2", "-O3"):
    dump = machine_pass(layout_src, [level], "schedule-block-layout")
    assert continues_testing(function(dump, "guarded")), (abi, level)
    assert not continues_testing(function(dump, "frequent_exit")), (abi, level)

def copied_store(body):
    return re.search(r"(?m)^  (%\d+:i32)\([^\n]* = x86.trunc %\d+:i64[^\n]*\n"
                     r"  x86.scalar.(?:pointer|indexed).store [^\n]*\1\(", body)

for flags, fold in (
    (["-O2"], True),
    (["-O3"], True),
    (["-O2", "-fno-peephole2"], False),
    (["-Os"], True),
    (["-Oz"], True),
    (["-Os", "-fno-peephole2"], False),
):
    dump = machine_pass(store_src, flags, "materialize-scalar-spills")
    for name in ("observe", "update"):
        assert bool(copied_store(function(dump, name))) != fold, (abi, flags, name)
    assert copied_store(function(dump, "keep_low")), (abi, flags, "keep_low")

# Keep the accumulator live through a store with too few registers
# for a separate low word. The store must consume the accumulator.
pressure = ["-O2", "-fno-unroll-loops", "-fcheck-machine-writes"]
pressure += ["-ffixed-" + reg for reg in
             ("r15", "r14", "r13", "r12", "rbx", "rbp", "r9", "r8", "rdi", "rsi")]
pressured = function(machine_pass(store_src, pressure, "materialize-scalar-spills"), "update")
assert "x86.scalar.indexed.store " in pressured and "x86.trunc " not in pressured, abi

if not {"avx2", "bmi2", "fma"} <= set(Path("/proc/cpuinfo").read_text().split()):
    sys.exit(77)

runner = layout_src.parents[2] / "support/native_entry.cpp"
for source in (layout_src, store_src):
    for flags in (
        *([pressure] if source == store_src else []),
        ["-O2"], ["-O3", "-fno-tree-loop-rotate"],
        ["-O3", "-fno-tree-loop-rotate", "-fno-cprop-registers", "-fno-peephole2"],
        ["-Os"], ["-Oz"],
    ):
        obj = directory / "probe.o"
        exe = directory / "probe"
        subprocess.run([*args, *flags, "-c", source, "-o", obj], check=True)
        subprocess.run([cxx, "-no-pie", "-DCROSS_ENTRY=test_entry", runner, obj, "-o", exe], check=True)
        subprocess.run([exe], check=True)
