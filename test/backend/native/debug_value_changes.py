# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check variable locations at rewrites, joins and returns."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

cc, arch = sys.argv[1:]
dump = shutil.which("llvm-dwarfdump")
disassemble = shutil.which("llvm-objdump")
if not dump or not disassemble:
    sys.exit(77)
source = Path(__file__).with_suffix(".x")
targets = {
    "x86_64": ["-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi"],
    "aarch64": ["-target", "aarch64-none-elf"],
    "mips": ["-target", "mips-unknown-elf", "-march=mips32r2", "-mabi=o32"],
    "arm": ["-target", "armv7-linux-gnueabihf"],
    "vr4300": ["-mprofile=vr4300-o32"],
}


def compile_case(target, level="-O2", source=source, options=()):
    obj = Path(source.stem + "-" + target + level + ".o")
    subprocess.run([cc, "-c", "-g", level, *options, *targets[target], source, "-o", obj], check=True)
    subprocess.run([dump, "--verify", obj], check=True)
    text = subprocess.check_output([disassemble, "-d", "--no-show-raw-insn", obj], text=True)
    info = subprocess.check_output([dump, "--debug-info", obj], text=True)
    return text, info


def variable(info, name):
    for die in re.split("DW_TAG_(?:variable|formal_parameter)", info)[1:]:
        attrs = die.split("\n\n")[0]
        if re.search(r'DW_AT_name\s+\("' + name + r'"\)', attrs):
            return attrs
    raise AssertionError(name)


def at(attrs, pc):
    ranges = re.findall(r"\[(0x\w+), (0x\w+)\): (.*)", attrs)
    return [expr.rstrip(")") for lo, hi, expr in ranges if int(lo, 16) <= pc < int(hi, 16)]


def body_of(text, function):
    return text.split("<" + function + ">:")[1].split("\n\n")[0]


def instruction(text, function, pattern):
    body = body_of(text, function)
    match = re.search(r"(?m)^\s*([0-9a-f]+):\s+" + pattern, body)
    assert match, body
    return int(match[1], 16), match.groups()[1:]


def stops(level, statement, case, target=arch):
    line, = [n for n, s in enumerate(case.read_text().splitlines(), 1) if statement in s]
    obj = f"{case.stem}-{target}{level}.o"
    rows = subprocess.check_output([dump, "--debug-line", obj], text=True)
    return [int(pc, 16) for pc in re.findall(rf"(?m)^(0x\w+)\s+{line}\s", rows)]


assignments = source.with_name("debug_info_assignments.x")


def first_stop(level, statement):
    return min(stops(level, statement, assignments))


def assigned_at(level, name, statement):
    _, attrs = compile_case(arch, level, assignments)
    return at(variable(attrs, name), first_stop(level, statement))


if arch == "arm":
    # The empty unrolled loop and the subsequent update lose their
    # instructions together. Only the update can describe the result.
    result = assigned_at("-O2", "collected", "value = other")
    assert result and "DW_OP_constu 0x41" in result[0], result
    sys.exit(0)

edges = source.with_name("debug_value_edges.x")
text, info = compile_case(arch)
for name in ("joined", "derived"):
    assert "DW_AT_location" not in variable(info, name), variable(info, name)
# Use a target with 64-bit registers for the wide expression.
wide = compile_case("vr4300")[1] if arch == "mips" else info
assert "DW_AT_location" not in variable(wide, "combined"), variable(wide, "combined")
if arch == "mips":
    # A stop on the line of an assignment comes before it, also where the
    # constant that it assigns has moved to its first use.
    number = 1 + source.read_text().split("settled = $::rotr")[0].count("\n")
    lines = subprocess.check_output([dump, "--debug-line", source.stem + "-vr4300-O2.o"], text=True)
    settled = variable(wide, "settled")
    assert "DW_OP_constu 0xe939cb879427baf7" in settled, settled
    for row in re.findall(rf"(?m)^(0x\w+)\s+{number}\s.*is_stmt", lines):
        assert not any("DW_OP_constu" in expr for expr in at(settled, int(row, 16))), settled

total = variable(info, "total")
if arch == "mips":
    pc, _ = instruction(text, "finish", r"jr\s+\$ra")
    # The result is computed in the delay slot. Neither PC has it yet.
    assert not at(total, pc) and not at(total, pc + 4), total
else:
    pc, _ = instruction(text, "finish", r"ret")
    assert len(at(total, pc)) == 1 and at(total, pc)[0].startswith("DW_OP_reg0 "), total

if arch == "aarch64":
    pc, (flag,) = instruction(text, "test_again", r"tbnz\s+w(\d+),")
    again = variable(info, "again")
    assert all(expr.startswith(f"DW_OP_reg{flag} ") for expr in at(again, pc)), again

if arch == "mips":
    pc, (reg,) = instruction(text, "accumulate", r"subu\s+\$(\d+), \$\d+, \$\2\b")
    amount = variable(info, "amount")
    assert at(amount, pc), amount
    for offset in (4, 8):
        assert all(not expr.startswith(f"DW_OP_reg{reg} ") for expr in at(amount, pc + offset)), amount
    pc, _ = instruction(text, "framed", r"addiu\s+\$sp, \$sp, -")
    mask = variable(info, "mask")
    assert all("DW_OP_entry_value" in expr for expr in at(mask, pc)), mask
else:
    assert "DW_AT_location" in variable(info, "part")
    assert "DW_AT_location" not in variable(info, "whole")

if arch == "x86_64":
    # DSE before promotion must end the old argument. The intervening
    # assignment may survive as the literal 172.
    for expr in assigned_at("-O1", "arg", "marker = 29"):
        assert "DW_OP_constu 0xac" in expr, expr
    # Only the loop body can stop on the addition. The address and
    # load hoisted to the preheader still see the unmodified limit.
    assert first_stop("-O1", "left--") < first_stop("-O1", "total += table")
    # Conversely an initializer that sinks into the normal exit must
    # not stop there and display the final counter as its initial value.
    loop = first_stop("-O1", "acc = acc * 37")
    assert all(pc < loop for pc in stops("-O1", "u32 late =", assignments))
    # The dead literal is available up to the first reassignment.
    initial = assigned_at("-O2", "sum", "trace = a")
    assert initial and "DW_OP_constu 0x13" in initial[0], initial
    assert not assigned_at("-O2", "sum", "trace = c")
    # A private call that no longer returns a result cannot supply it.
    assert not assigned_at("-O2", "unused", "observation = 97")
    # The update in an empty forwarding block still reaches the exit.
    assert assigned_at("-Og", "index", "return marker")
    # Rebalancing the sum moves this addition beyond the increment.
    # The register already holds the next iteration's counter.
    assert not assigned_at("-O3", "counter", "total = (total + stride)")

    text, info = compile_case(arch, "-Os")
    pc, _ = instruction(text, "carried", r"xorq\s+%rdi,")
    # The initial value in RDI survives for the XOR. The loop's result
    # is the quotient, which is still in RAX.
    running = variable(info, "running")
    assert at(running, pc) == ["DW_OP_reg0 RAX"], running

    text, info = compile_case(arch, "-O2", edges)
    pc, _ = instruction(text, "choose", r"addq\s+%rdi, %rax")
    selected = variable(info, "selected")
    assert at(selected, pc) == ["DW_OP_reg0 RAX"], selected

    _, (reg, following) = instruction(text, "masked", r"shrl\s+\$0xa, %e(\w+)\n\s*([0-9a-f]+):")
    field = variable(info, "field")
    starts = [int(lo, 16) for lo in re.findall(r"\[(0x\w+), ", field)]
    assert min(starts) == int(following, 16), field
    assert at(field, min(starts)) == [f"DW_OP_reg4 R{reg.upper()}"], field

if arch == "aarch64":
    # Conversion shared by the two arms happens before the branch.
    # Its PC cannot stop in the first arm ahead of the XOR.
    compile_case(arch, "-O2", assignments)
    assert first_stop("-O2", "h ^= b") < first_stop("-O2", "marker = (u32)x + h")
    # With the empty block behind both arms, each arm restores for itself.
    text, info = compile_case(arch, "-O1", edges, ["-fno-tree-cfg-cleanup"])
    arg = variable(info, "arg")
    body = body_of(text, "separated")
    _, (reg,) = instruction(text, "separated", r"mov\s+w(\d+), w0\b")
    restores = re.findall(r"(?m)^\s*([0-9a-f]+):\s+ldp\s+x" + reg + ", ", body)
    assert len(restores) == 2, body
    for address in restores:
        pc = int(address, 16)
        assert at(arg, pc) == [f"DW_OP_reg{reg} W{reg}"], arg
        assert all(not expr.startswith(f"DW_OP_reg{reg} ") for expr in at(arg, pc + 4)), arg

if arch == "mips":
    text, info = compile_case(arch, "-Os")
    pc, (reg, dest) = instruction(text, "test_again", r"beqz\s+\$(\d+), (0x\w+)")
    slot, _ = instruction(text, "test_again", r"sll\s+\$" + reg + ", ")
    assert slot == pc + 4, text
    again = variable(info, "again")
    assert at(again, pc), again
    # The ordinary slot writes on both paths, even on the path which
    # would not have executed the shift at its original position.
    for addr in (pc + 8, int(dest, 16)):
        assert all(not expr.startswith(f"DW_OP_reg{reg} ") for expr in at(again, addr)), again

    text, info = compile_case(arch, "-O2", edges)
    bits = variable(info, "bits")
    # The loop complements this constant an even number of times.
    assert "DW_OP_constu 0x30000f8" in bits and "DW_OP_constu 0xffffffff" in bits, bits
    assert "DW_OP_constu 0x0," not in bits, bits

    text, info = compile_case(arch, "-O3", edges, ["-fno-ipa-ra"])
    current = variable(info, "current")
    call, _ = instruction(text, "reload", r"jal\s")
    load, _ = instruction(text, "reload", r"lw\s+\$\d+, (?:0x)?\w+\(\$sp\)\n\s*\w+:\s+xor\s")
    assert load == call + 8, text
    # At the reload of a return operand, current has not been updated
    # yet. Its old value still applies at the XOR on the previous line.
    assert not at(current, load) and at(current, load + 4), current
