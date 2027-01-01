#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compile, link and run the PowerPC programs for one ABI."""

import re
import shutil
import subprocess
import sys
from pathlib import Path

cc, assembler, ld, abi = sys.argv[1:5]
work = Path(sys.argv[5])
work.mkdir(parents=True, exist_ok=True)
root = Path(__file__).parent
target = ["-target", "powerpc-unknown-linux-gnu"]
qemu = shutil.which("qemu-ppc") or shutil.which("qemu-ppc-static")


def run(*args):
    subprocess.run(args, check=True, timeout=60)


if dump := shutil.which("llvm-dwarfdump"):
    # Both parameters spill as words. Their low bytes follow the padding.
    narrow = work / "narrow.x"
    narrow.write_text("global void pause();\n"
                      "global u32 probe(u8 small, u16 half) { pause(); return (u32)small + (u32)half; }\n")
    obj = work / "narrow.o"
    run(cc, *target, f"-mabi={abi}", "-g", "-O0", "-c", narrow, "-o", obj)
    info = subprocess.check_output([dump, "--debug-info", obj], text=True)
    for name, low in (("small", 3), ("half", 2)):
        die = info.split(f'("{name}")', 1)[1].split("\n0x", 1)[0]
        offsets = re.findall(r"DW_OP_fbreg (-?\d+)", die)
        assert offsets and all(int(offset) % 4 == low for offset in offsets), (name, offsets)

startup = root.parents[2] / "backend/native/linux_start.x"
run(cc, *target, f"-mabi={abi}", "-O2", "-DTEST_MAIN=test", "-c", startup, "-o", work / "start.o")
run(assembler, *target, root / "context.s", "-o", work / "context.o")

# A few cases need an independent assembly caller to check register contents.
start = """.text
.globl _start
_start:
    stwu 1,-16(1)
    bl test
    li 0,1
    sc
"""

for cpu, tune in (("espresso", "750"), ("broadway", "espresso")):
    for level in ("O0", "O2"):
        text = subprocess.check_output([cc, *target, f"-mabi={abi}", f"-march={cpu}", f"-mtune={tune}",
                                        f"-{level}", "-fcheck-machine-writes", "-S", root / "atomics.x",
                                        "-o", "-"], text=True)
        words = [line.strip() for line in text.splitlines()]
        stores = [n for n, word in enumerate(words) if word.startswith("stwcx.")]
        assert stores and text.count("dcbst ") == (len(stores) if cpu == "espresso" else 0)
        if cpu == "espresso":
            for n in stores:
                assert words[n - 1] == "dcbst " + words[n].split(",", 1)[1], words[n - 1:n + 1]

text = subprocess.check_output([cc, *target, f"-mabi={abi}", "-O2", "-S", root / "memory.x", "-o", "-"], text=True)
bodies = {name: body for name, body in re.findall(r"^(\w+):\n(.*?)^\.size \1\b", text, re.M | re.S)}
for name, used in {"load_word": "lwbrx", "half_at": "lhbrx", "store_at": "stwbrx", "store_half": "sthbrx",
                   "length_of": "lwbrx", "set_length": "stwbrx", "store_real": "stwbrx", "ports": "lwbrx",
                   "sum_halves": "lhau", "clamp": "lwzu", "pairs": "lwzu"}.items():
    assert re.search(rf"\t{used} ", bodies[name]), (name, used, bodies[name])
for name, op, offset in (("far_read", "lwz", -32768), ("far_write", "stw", 32764)):
    assert "\taddis " in bodies[name] and re.search(rf"\t{op} .*?,{offset}\(", bodies[name]), bodies[name]
for name in ("last_byte", "read_last"):
    assert bodies[name].count("\taddis ") == 1 and ",-32768" in bodies[name], bodies[name]
assert bodies["bounds"].count("\taddis ") == 2 and bodies["bounds"].count("\taddi ") == 1, bodies["bounds"]
assert all("\t" + op + " " in bodies["duplicate"] for op in ("lbzu", "stbu", "bdnz")), bodies["duplicate"]
# The inner loop has separate tests on entry and after each output.
assert len(re.findall(r"\tcmplwi [^\n]+,7$", bodies["expand"], re.M)) == 2, bodies["expand"]
assert "rlwinm" not in bodies["narrow_sum"], bodies["narrow_sum"]
for name, op in (("read_real", "lfs"), ("write_real", "stfs")):
    assert f"\t{op} " in bodies[name] and "(%r1)" not in bodies[name], bodies[name]
packed = bodies["exchange_real"]
assert re.search(r"\tlwz .*?,1\(", packed) and re.search(r"\tstw .*?,1\(", packed), packed
# The bytes of a value with two readers are exchanged in registers.
assert "brx" not in bodies["both"] and "cmplw" not in bodies["clamp"], (bodies["both"], bodies["clamp"])

for option in ("-fdiv-by-constant", "-fno-div-by-constant"):
    text = subprocess.check_output([cc, *target, f"-mabi={abi}", "-O2", option, "-S",
                                    root / "integers.x", "-o", "-"], text=True)
    decimal = text.split("\ndecimal:\n")[1].split(".size")[0]
    assert ("mulhwu " in decimal) == (option == "-fdiv-by-constant")
    assert "divwu " in text.split("\ndivrem:\n")[1].split(".size")[0]

# The live-across-call cases below execute both return paths with up
# to 18 saved registers. Check both sides of an instruction line.
for level in ("-O2", "-Os"):
    text = subprocess.check_output([cc, *target, f"-mabi={abi}", level, "-S", root / "frames.x",
                                    "-o", "-"], text=True)
    long_run = text.split("\nsave9:\n")[1].split(".size")[0]
    assert "\tstmw " in long_run and "\tlmw " in long_run, long_run
    saves = text.split("\nsave8:\n")[1].split(".size")[0]
    assert ("\tstmw " in saves) == (level == "-Os")
    assert ("\tlmw " in saves) == (level == "-Os")
    if level == "-O2":
        assert saves.count("\tstw ") >= 8

for combine in ("-fmachine-combine", "-fno-machine-combine"):
    text = subprocess.check_output([cc, *target, f"-mabi={abi}", "-O2", combine, "-S", root / "floating.x",
                                    "-o", "-"], text=True)
    put = text.split("\nput_word:\n")[1].split(".size")[0]
    assert "stfiwx " in put and ("lwz " not in put) == (combine == "-fmachine-combine"), put
    total = text.split("\nsum_words:\n")[1].split(".size")[0]
    assert total.count("\tlfd ") == 3, total
    assert total.count("\tstw ") == (3 if combine == "-fmachine-combine" else 4), total
    small = text.split("\nas_float:\n")[1].split(".size")[0]
    assert ("frsp " not in small) == (combine == "-fmachine-combine"), small

model = root.parents[2] / "middle/floating_environment/environments.xm"
text = subprocess.check_output([cc, *target, f"-mabi={abi}", "-O2", f"--model={model}", "-mprofile=trapping-fp",
                                "-ffp-exception-behavior=strict", "-S", root / "floating.x", "-o", "-"], text=True)
branch = text.split("\nbefore_branch:\n")[1].split(".size")[0]
assert 0 <= branch.find("\tfcmp") < branch.find("\tstw "), branch

if abi == "x":
    def timings(cpu):
        costs = subprocess.check_output([cc, *target, "-march=603", f"-mtune={cpu}", "--print-costs"], text=True)
        return {op: (latency, issue) for op, latency, issue in
                re.findall(r"^(\S+)  latency: ([0-9-]+)  issue: ([0-9-]+)", costs, re.M)}

    costs = timings("broadway")
    assert costs["mulli"] == ("2-3", "2-3") and costs["mullw"] == ("2-5", "2-5")
    assert costs["mulhwu"] == ("2-6", "2-6") and costs["adde"] == ("2", "2")
    assert costs["fdivs"] == ("18", "18") and costs["fcmpu"] == ("3", "2")
    assert timings("603")["adde"] == ("1", "1")

    for tune in ("broadway", "603"):
        text = subprocess.check_output([cc, *target, "-mabi=x", "-O2", "-march=603", f"-mtune={tune}",
                                        "-S", root / "dispatch_order.x", "-o", "-"], text=True)
        centered = text.split("\ncentered:\n")[1].split(".size")[0]
        assert bool(re.search(r"mullw %r[0-9]+,%r4,", centered)) == (tune == "broadway"), centered

    # Keep at most one partial sum and two inputs live at a time.
    text = subprocess.check_output([cc, *target, "-mabi=x", "-O2", "-fno-schedule-insns2",
                                    "-S", root / "dispatch_order.x", "-o", "-"], text=True)
    dot = text.split("\ndot:\n")[1].split(".size")[0]
    assert dot.count("\tfmuls ") == 4 and len(set(re.findall(r"%f[0-9]+", dot))) <= 3, dot

    delta = text.split("\nlow_delta:\n")[1].split(".size")[0]
    assert "subfe" not in delta, delta
    for name, op in (("offset", "addze"), ("below", "addme")):
        body = text.split(f"\n{name}:\n")[1].split(".size")[0]
        assert f"\t{op} " in body, body

    # Starting the load before the independent add can hide a cycle
    # when the first dispatch group has just one slot available.
    for flag in ("-fschedule-insns2", "-fno-schedule-insns2"):
        text = subprocess.check_output([cc, *target, "-mabi=x", "-O2", flag, "-S", root / "dispatch_order.x",
                                        "-o", "-"], text=True)
        step = text.split("\nstep:\n")[1].split(".size")[0]
        assert "\tlwz " in step and "\taddi " in step
        assert (step.index("\tlwz ") < step.index("\taddi ")) == (flag == "-fschedule-insns2")

        if flag == "-fschedule-insns2":
            early = text.split("\nearly_test:\n")[1].split(".size")[0]
            assert 0 <= early.find("\trlwinm. ") < early.find("\tmullw "), early

    def roots(*flags):
        text = subprocess.check_output([cc, *target, "-mabi=x", "-O2", "-fcheck-machine-writes", *flags,
                                        "-S", root / "roots.x", "-o", "-"], text=True)
        return dict(re.findall(r"^(\w+):\n(.*?)^\.size \1\b", text, re.M | re.S))

    ordinary = roots()
    for name in ("single_root", "double_root"):
        assert "frsqrte " in ordinary[name] and "fmadd " in ordinary[name] and "fdiv" not in ordinary[name]
    assert "frsqrte " not in roots("-march=generic")["double_root"]
    assert "fdivs " in ordinary["inverse"]
    fast = roots("-ffast-math")
    for name in ("inverse", "ratio"):
        assert "frsqrte " in fast[name] and "fdiv" not in fast[name]
    assert "fdivs " in roots("-ffast-math", "-fno-machine-combine")["inverse"]
    strict = roots(f"--model={model}", "-mprofile=flags-fp", "-ffp-exception-behavior=strict")
    for name in ("single_root", "double_root"):
        assert 0 <= strict[name].find("mffs ") < strict[name].find("mtfsb0 ") < strict[name].find("mtfsf ")

    tests = root.parents[2]
    for name, entry, expected in (("int128_shifts", "int128_shifts_entry", 1),
                                  ("conversion/int128_float", "int128_float_entry", 180)):
        run(cc, *target, "-mabi=x", "-O2", "-DTEST_MAIN=" + entry, "-c", startup, "-o", work / "wide-start.o")
        for level in ("O0", "O2", "Os"):
            run(cc, *target, "-mabi=x", f"-{level}", "-fcheck-machine-writes", "-c",
                tests / "backend/native" / f"{name}.x", "-o", work / "wide.o")
            run(ld, work / "wide-start.o", work / "wide.o", "-o", work / "wide")
            if qemu:
                status = subprocess.run([qemu, "-cpu", "750", work / "wide"], timeout=15).returncode
                assert status == expected, (entry, level, status)

    # Check the four result words independently of the compiler's caller.
    source = tests / "target/mips/int128_codegen.x"
    (work / "wide.s").write_text(start.replace("bl test", """bl words
        xori 3,3,1
        xori 4,4,2
        xori 5,5,3
        xori 6,6,4
        or 3,3,4
        or 3,3,5
        or 3,3,6"""))
    run(assembler, *target, work / "wide.s", "-o", work / "wide-start.o")
    run(cc, *target, "-O2", "-c", source, "-o", work / "wide.o")
    run(ld, work / "wide-start.o", work / "wide.o", "-o", work / "wide")
    if qemu:
        run(qemu, "-cpu", "750", work / "wide")
else:
    # Independent caller. r3 points to the result, r4 and r5 to the
    # copies. A carry into the third word also checks memory order.
    (work / "wide.s").write_text(start.replace("bl test", """stwu 1,-80(1)
        addi 3,1,16
        addi 4,1,32
        addi 5,1,48
        li 6,0
        li 7,1
        li 8,-1
        stw 7,0(4)
        stw 8,4(4)
        stw 8,8(4)
        stw 8,12(4)
        stw 6,0(5)
        stw 6,4(5)
        stw 6,8(5)
        stw 7,12(5)
        bl add
        lwz 3,16(1)
        lwz 4,20(1)
        lwz 5,24(1)
        lwz 6,28(1)
        xori 3,3,2
        or 3,3,4
        or 3,3,5
        or 3,3,6"""))
    run(assembler, *target, work / "wide.s", "-o", work / "wide-start.o")
    run(cc, *target, f"-mabi={abi}", "-O2", "-c", root.parents[2] / "target/mips/int128_codegen.x",
        "-o", work / "wide.o")
    run(ld, work / "wide-start.o", work / "wide.o", "-o", work / "wide")
    if qemu:
        run(qemu, "-cpu", "750", work / "wide")

if abi == "sysv_ppc":
    # Only the back chain and the link word belong to a register-only
    # call. The caller can keep a local at offset 8 despite SP alignment.
    (work / "padding.s").write_text(start.replace("bl test", """li 3,23
        stw 3,8(1)
        bl forward
        lwz 4,8(1)
        xor 3,3,4"""))
    (work / "padding.x").write_text("""
[[noinline]] global i32 ninth(i32 a, i32 b, i32 c, i32 d, i32 e, i32 f, i32 g, i32 h, i32 i) {
    return a + i;
}
global i32 forward(i32 a) {
    return ninth(a - 1, 2, 3, 4, 5, 6, 7, 8, 1);
}
""")
    run(assembler, *target, work / "padding.s", "-o", work / "caller.o")
    for level in ("O1", "O2", "Os", "Oz"):
        run(cc, *target, f"-mabi={abi}", f"-{level}", "-fcheck-machine-writes", "-c",
            work / "padding.x", "-o", work / "padding.o")
        run(ld, work / "caller.o", work / "padding.o", "-o", work / "padding")
        if qemu:
            run(qemu, "-cpu", "750", work / "padding")

for source in sorted(root.glob("*.x")):
    if source.name == "frames.x":
        # One instruction per call, more than a conditional branch can span.
        text = source.read_text().replace("$::_nop();", "$::_nop();\n" * 8200)
        source = work / source.name
        source.write_text(text)
    runs = [(level, ()) for level in ("O0", "Og", "O1", "O2", "O3", "Os", "Oz")]
    if source.name == "frames.x":
        # Any free register can form the address of a far slot.
        runs += [(level, range(first, 13)) for level in ("O0", "O2", "Os") for first in (11, 5)]
    for level, fixed in runs:
        program = work / f"{source.stem}-{level}{len(fixed) or ''}"
        unit = program.with_suffix(".o")
        run(cc, *target, f"-mabi={abi}", f"-{level}", "-fcheck-machine-writes", "-g",
            *(f"-ffixed-r{n}" for n in fixed), "-c", source, "-o", unit)
        helpers = [work / "context.o"] if source.name == "scheduling.x" else []
        run(ld, work / "start.o", *helpers, unit, "-o", program)
        if qemu:
            status = subprocess.run([qemu, "-cpu", "750", program], timeout=15).returncode
            if status:
                sys.exit(f"{abi} {source.name} -{level}: status {status}")

# Back chains and caller link slots have independent offsets and presence.
(work / "chain.xm").write_text("""
abi "moved" { inherits = "sysv_ppc"; argument_stack_base = 32; back_chain = 12; link_word = 8; }
abi "chain" { architecture = "powerpc"; inherits = "x"; argument_stack_base = 16; back_chain = 0; }
""")
(work / "chain.x").write_text("""
[[noinline, abi("moved")]] global i32 read_chain(uptr caller, u32 n) {
    stack volatile u32 words[5];
    words[4] = n;
    if (*(volatile uptr*)($::stack_address() + 12) != caller) return 1;
    volatile u32 cells[n];
    cells[n - 1] = words[4];
    if (*(volatile uptr*)($::stack_address() + 12) != caller) return 2;
    if ((uptr)cells - $::stack_address() < 32) return 3;
    return cells[n - 1] != n;
}
[[noinline, abi("chain")]] global i32 forward(uptr caller, u32 n) {
    volatile i32 result = read_chain($::stack_address(), n);
    if (*(volatile uptr*)$::stack_address() != caller) return 4;
    return result;
}
global i32 test() {
    volatile u32 n = 5;
    volatile i32 result = forward($::stack_address(), n);
    return result;
}
""")
for level in ("O0", "O2", "Os"):
    run(cc, *target, f"--model={work / 'chain.xm'}", f"-mabi={abi}", f"-{level}", "-g",
        "-fcheck-machine-writes", "-c", work / "chain.x", "-o", work / "chain.o")
    run(ld, work / "start.o", work / "chain.o", "-o", work / "chain")
    if qemu:
        run(qemu, "-cpu", "750", work / "chain")

# An ABI that passes floating values in word registers, doubles in two.
(work / "words.xm").write_text("""abi "words" {
    inherits = "sysv_ppc";
    rule "floating" { match = ["floating"]; action = "direct"; bank = "integer"; min_bits = 32; max_bits = 32; }
    rule "floating-soft" { match = ["floating"]; action = "direct"; bank = "integer"; min_bits = 32; max_bits = 32; }
    rule "floating-soft-wide-argument" {
        match = ["floating"]; action = "split"; bank = "integer"; min_bits = 33; max_bits = 64; unit_bits = 32;
        cursor_alignment = 2; stack_alignment = 8; register_failure = "exhaust"; applies_to = ["arguments"];
    }
    rule "floating-soft-wide-result" {
        match = ["floating"]; action = "split"; bank = "integer"; min_bits = 33; max_bits = 64; unit_bits = 32;
        applies_to = ["results"];
    }
}
""")
(work / "words.x").write_text("""
[[abi("words"), noinline]] global f64 mix(f64 a, i32 b, f32 c, f64 d) { return a * (f64)b + (f64)c - d; }
global i32 test() { return mix(1.5, 4, 2.5f32, 0.25) != 8.25; }
""")
for level in ("O0", "O2"):
    run(cc, *target, f"--model={work / 'words.xm'}", f"-mabi={abi}", f"-{level}", "-c", work / "words.x", "-o", work / "words.o")
    run(ld, work / "start.o", work / "words.o", "-o", work / "words")
    if qemu:
        run(qemu, "-cpu", "750", work / "words")
if not qemu:
    print("skipping: qemu-ppc is not installed")
