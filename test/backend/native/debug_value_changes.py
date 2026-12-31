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
    "thumb1": ["-target", "armv4t-linux-gnueabi", "-mthumb"],
    "mips-linux": ["-target", "mips-linux-gnu"],
    "mips64": ["-target", "mips64-linux-gnuabi64"],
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
    return [int(pc, 16) for pc in re.findall(rf"(?m)^(0x\w+)\s+{line}\s.*\bis_stmt\b", rows)]


assignments = source.with_name("debug_info_assignments.x")


def first_stop(level, statement):
    return min(stops(level, statement, assignments))


def assigned_at(level, name, statement):
    _, attrs = compile_case(arch, level, assignments)
    return at(variable(attrs, name), first_stop(level, statement))


positions = source.with_name("debug_info_positions.x")
boundaries = source.with_name("debug_info_boundaries.x")
if arch == "arm":
    # The prologue materializes both addresses for the record choice.
    # Later, an address common to both arms is rebuilt at the join.
    # Neither preparation executes the statement using the address.
    compile_case(arch, "-Og", positions)
    for update, use in (("partial += tick", "struct Row row ="),
                        ("progress += next", "progress += hash")):
        assert min(stops("-Og", update, positions)) < min(stops("-Og", use, positions))
    # The new assignment precedes both halves of a wide literal.
    _, detail = compile_case(arch, "-O2", positions)
    at_call = min(stops("-O2", "called = mix", positions))
    newer = at(variable(detail, "fresh"), at_call)
    assert newer and at(variable(detail, "first"), at_call) == newer
    assert at(variable(detail, "old"), at_call) != newer
    # The empty unrolled loop and the subsequent update lose their
    # instructions together. Only the update can describe the result.
    result = assigned_at("-O2", "collected", "value = other")
    assert result and "DW_OP_constu 0x41" in result[0], result
    # Rebuilding the address at its use must not bring back the
    # earlier parameter binding carried by the original definition.
    recipe = source.with_name("debug_info_recipe.x")
    _, info = compile_case("thumb1", "-O2", recipe)
    pc = min(stops("-O2", "g[(u32)((u64)", recipe, "thumb1"))
    current = at(variable(info, "c"), pc)
    assert current and "DW_OP_constu 0xac" in current[0], current

    # Splitting a hoisted comparison into high and low words must not
    # put a stop in the arm before even the first test of n.
    text, _ = compile_case(arch, "-O1", boundaries)
    test, _ = instruction(text, "count_bits", r"b\w*\s")
    assert min(stops("-O1", "total +=", boundaries)) > test

    # A multiplication expanded into shifts and adds must not
    # inherit the constant assigned by the following statement.
    _, info = compile_case(arch, "-Og", boundaries)
    param = variable(info, "b")
    changed = at(param, min(stops("-Og", "return check(h", boundaries)))
    assert changed and at(param, min(stops("-Og", "h = h * 31", boundaries))) != changed

    # On a 32-bit target only the halves of a 64-bit argument are
    # assigned. Its cell keeps the value that the caller passed.
    versions = source.with_name("debug_info_versions.x")
    _, detail = compile_case(arch, "-O2", versions)
    after = min(stops("-O2", "observed = h + 2", versions))
    assert not any("DW_OP_fbreg" in e for e in at(variable(detail, "wide"), after))

    # On ARMv4T the BL in an indirect call returns to the branch
    # over the local stub, four bytes before the end of the sequence.
    text, info = compile_case("thumb1", "-O2", boundaries)
    call, _ = instruction(text, "through_stub", r"bl\s")
    scope = info.split('("through_stub")')[1].split("DW_TAG_subprogram")[0]
    pc, = re.findall(r"DW_AT_call_return_pc\s+\((0x\w+)", scope)
    assert int(pc, 16) == call + 4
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

    text, info = compile_case(arch, "-O3", edges, ["-fno-ipa-ra", "-ffixed-s6", "-ffixed-s7", "-ffixed-t8"])
    current = variable(info, "current")
    call, _ = instruction(text, "reload", r"jal\s")
    load, _ = instruction(text, "reload", r"lw\s+\$\d+, (?:0x)?\w+\(\$sp\)\n\s*\w+:\s+xor\s")
    assert load == call + 12, text
    # At the reload of a return operand, current has not been updated
    # yet. Its old value still applies at the XOR on the previous line.
    assert not at(current, load) and at(current, load + 4), current

    # A temporary evicted for the last call reuses a dead operand's slot.
    few = ["-ffixed-" + s for s in "t4 t5 t6 t7 s2 s3 s4 s5 s6 s7".split()]
    pressure = source.with_name("debug_info_pressure.x")
    _, info = compile_case("mips64", "-Og", pressure, few)
    used = at(variable(info, "v2"), min(stops("-Og", "return ", pressure, "mips64")))
    assert not any("DW_OP_fbreg" in expr for expr in used), used

    # A reload moved ahead of the subtraction cannot yet display its result.
    scheduled = source.with_name("debug_info_scheduled.x")
    _, info = compile_case(arch, "-O2", scheduled)
    step = at(variable(info, "remaining"), min(stops("-O2", "if (pc >=", scheduled)))
    assert not any("DW_OP_reg" in expr for expr in step), step

if arch == "aarch64":
    _, detail = compile_case(arch, "-O2", positions)
    # A load moved into a predecessor cannot stop at the update in
    # the join. Its earlier statement still sees the original value.
    change = min(stops("-O2", "before_load +=", positions))
    assert change < min(stops("-O2", "*p ^= adjust", positions))
    assert any("DW_OP_constu 0x7" in e for e in at(variable(detail, "before_load"), change))
    # Promoting the load and store out of the loop must not step
    # through the loop body before the first increment.
    total = min(stops("-O2", "total += index", positions))
    assert all(pc >= total for pc in stops("-O2", "counters[0] ^=", positions))
    # Neither unconditional computation of a conditional update
    # should step into the arm before the condition is tested.
    choice = min(stops("-O2", "if (i & 1)", positions))
    assert all(pc >= choice for pc in stops("-O2", "h ^= key", positions))
    # Removing dead loads and then their lifetime markers must keep
    # the two earlier additions after the join defining folded.
    final = min(stops("-O2", "folded += 37", positions))
    assert not at(variable(detail, "folded"), final)

if arch == "mips":
    # A delayed subtraction may execute after a call, when the
    # caller's former register contents no longer describe its inputs.
    compile_case(arch, "-Os", positions)
    call = min(stops("-Os", "argument = convert", positions))
    assert all(pc <= call for pc in stops("-Os", "left - right", positions))

transfers = source.with_name("debug_info_transfers.x")
if arch == "x86_64":
    # PHI copies deliver the accumulator even on the arm that
    # overwrites it without reading it. The call has yet to execute.
    _, detail = compile_case(arch, "-O2", transfers)
    before = min(stops("-O2", "accum = call", transfers))
    assert at(variable(detail, "accum"), before)
    # Exiting an arm cannot revisit the test with the new value of h.
    write = min(stops("-O2", "sink = h", transfers))
    test = stops("-O2", "if (x & 1)", transfers)
    assert test and max(test) < write
    # A peeled loop with a discarded result can still change a
    # variable. A constant from before it cannot span the following call.
    peeled = source.with_name("debug_info_peel.x")
    limited = ["-ffixed-" + s for s in "rbx r9 r10 r11 r12 r13 r14 r15".split()]
    _, detail = compile_case(arch, "-O2", peeled, limited)
    before = min(stops("-O2", "Inspect hidden", peeled))
    assert not at(variable(detail, "hidden"), before)

if arch == "mips":
    # A sign extension can start before the element has been fetched.
    # Its preparatory shift is not a stop on the signed comparison.
    compile_case("mips64", "-O1", transfers)
    element = min(stops("-O1", "next = p[k]", transfers, "mips64"))
    assert min(stops("-O1", "low = low", transfers, "mips64")) > element

    # Liveness on the backedge does not extend a register through
    # another operand's reload. A copy is made only on some paths.
    crossing = source.with_name("debug_info_crossing.x")
    _, detail = compile_case("mips64", "-Os", crossing, few)
    before = min(stops("-Os", "Inspect hold", crossing, "mips64"))
    assert not any("DW_OP_reg" in e for e in at(variable(detail, "hold"), before))

    # A reload that moves from another origin must not inherit
    # the accumulator from before the update it crossed.
    unknown = source.with_name("debug_info_unknown.x")
    _, detail = compile_case("mips64", "-O2", unknown, few)
    before = min(stops("-O2", "Inspect current", unknown, "mips64"))
    assert not any("DW_OP_reg" in e for e in at(variable(detail, "current"), before))

    # The branch to the common suffix still follows the assignment.
    tail = source.with_name("debug_info_tail.x")
    _, detail = compile_case(arch, "-Os", tail, few)
    before = min(stops("-Os", "Inspect updated", tail))
    current = at(variable(detail, "updated"), before)
    assert current and current == at(variable(detail, "acc"), before)

exits = source.with_name("debug_info_exit.x")
if arch == "x86_64":
    # A delayed write to memory on loop exit is not another visit
    # to the assignment in the body, with the index already advanced.
    compile_case(arch, "-O2", exits)
    assert not stops("-O2", "result = x", exits)

if arch == "mips":
    # Decomposing a product moved into the preheader must not step
    # into the second statement before the loop has started.
    compile_case("mips64", "-O2", exits)
    first = min(stops("-O2", "value ^= amounts", exits, "mips64"))
    assert min(stops("-O2", "value += x", exits, "mips64")) > first

units = source.with_name("debug_info_units.x")
if arch in ("x86_64", "arm", "mips", "aarch64"):
    # The following assignment must wait for the last word of
    # the copy. At its first load old still controls the branch.
    _, detail = compile_case(arch, "-O2", units)
    before = min(stops("-O2", "table[3] =", units))
    current = at(variable(detail, "old"), before)
    assert not current or current != at(variable(detail, "k"), before)
    # tmp is only written on the arm calling read_word. Its address
    # stays hidden until then, and the write cannot revisit its initializer.
    assert not stops("-O2", "tmp = b", units)

if arch == "mips":
    # The update of running was scheduled before the previous
    # statement. A live edge alone cannot prove the old value.
    reuse = source.with_name("debug_info_reuse.x")
    _, detail = compile_case("mips64", "-O2", reuse)
    before = min(stops("-O2", "Inspect running", reuse, "mips64"))
    assert not at(variable(detail, "running"), before)

    # The high part of a global address can run before offset changes.
    # The source row belongs on the access itself.
    text, _ = compile_case(arch, "-O2", units)
    high, _ = instruction(text, "fetch", r"lui\b")
    load = stops("-O2", "word = latest", units)
    assert load and high not in load

if arch == "x86_64":
    # The addition is now shared. A stop on either arm's original
    # statement would see the assignment to y that came after it.
    compile_case(arch, "-Os", boundaries)
    assert not stops("-Os", "First arm", boundaries)
    assert not stops("-Os", "Second arm", boundaries)

if arch in ("x86_64", "aarch64", "mips"):
    # The argument temporary's lifetime end disappears. The dead
    # assignment after that call still ends the earlier constant.
    _, detail = compile_case(arch, "-O2", boundaries)
    arg = variable(detail, "value")
    old = at(arg, min(stops("-O2", "first = consume", boundaries)))
    assert old
    for statement in ("second = slot", "return first"):
        assert at(arg, min(stops("-O2", statement, boundaries))) != old

if arch == "aarch64":
    # A store pair must not pick up the assignment after both writes.
    text, info = compile_case(arch, "-O1", boundaries)
    pair, _ = instruction(text, "write_pair", r"stp\s")
    word = variable(info, "first_word")
    after = at(word, min(stops("-O1", "return y + first_word", boundaries)))
    assert after and at(word, pair) != after

expansion = source.with_name("debug_info_expansion.x")
if arch == "aarch64":
    # Only the final iteration visits this arm. The first iteration's
    # constant must not win when the intermediate updates disappear.
    _, detail = compile_case(arch, "-O2", expansion)
    pc = min(stops("-O2", "h += take(", expansion))
    index = at(variable(detail, "index"), pc)
    assert not index or index == ["DW_OP_constu 0x2, DW_OP_stack_value"], index

    # Splitting a hoisted index must not put a stop for the array
    # access in front of the accumulation that precedes it.
    compile_case(arch, "-Os", expansion)
    assert min(stops("-Os", "result += i", expansion)) < min(stops("-Os", "result ^=", expansion))

if arch == "mips":
    # Each instruction expanding the invariant byte swap remains moved.
    compile_case("mips-linux", "-O1", expansion)
    add = min(stops("-O1", "h += i", expansion, "mips-linux"))
    assert add < min(stops("-O1", "h ^= $::bswap", expansion, "mips-linux"))

if arch == "x86_64":
    flags = source.with_name("debug_info_loop_flags.x")
    # A comparison or increment placed early by the scheduler cannot
    # supply the loop's incoming value. A definition sunk beyond the
    # loop exit must end the old location at the original assignment.
    for level, statement, name in (
        ("-O3", "Before increment", "steps"),
        ("-Os", "Before comparison", "more"),
        ("-Os", "After loop", "t1"),
    ):
        _, detail = compile_case(arch, level, flags)
        pc = min(stops(level, statement, flags))
        assert not at(variable(detail, name), pc)

    # After rotation the cast of the old header phi describes only
    # the initial guard. The same PC can run for several outer indices.
    _, detail = compile_case(arch, "-O2", flags)
    pc = min(stops("-O2", "sum += items", flags))
    assert not any("DW_OP_stack_value" in expr for expr in at(variable(detail, "outer"), pc))

versions = source.with_name("debug_info_versions.x")
if arch == "x86_64":
    # What a loop computes in place of a sum runs after the assignments
    # that follow it. At the last one the new value is not there yet.
    _, detail = compile_case(arch, "-O3", versions, ["-fno-unroll-loops"])
    assert not at(variable(detail, "first"), min(stops("-O3", "second = table", versions)))
    # A selector does not survive the jump through a table.
    _, detail = compile_case(arch, "-Og", versions)
    selector = at(variable(detail, "selector"), min(stops("-Og", "return x * scale", versions)))
    assert not any(e.startswith("DW_OP_reg") for e in selector), selector

    text, detail = compile_case(arch, "-O2", versions)

    def held(name, statement, which=min):
        return at(variable(detail, name), which(stops("-O2", statement, versions)))

    # The initial value ends where a dead store through a pointer was, and
    # on the way around a loop whose first test was copied.
    assert not any("DW_OP_constu" in e for e in held("low", "state += low"))
    assert not any("DW_OP_constu" in e for e in held("trip", "observed = trip"))
    # The code in front of a prologue inside the function has places too.
    pc, _ = instruction(text, "framed_arm", r"subq\s+\$0x8, %rsp")
    assert pc == min(stops("-O2", "observed = mix(sum", versions))
    framed = detail.split('("framed_arm")')[1]
    assert not any(e.startswith("DW_OP_reg") for e in at(variable(framed, "b"), pc)), framed
    # A stack argument's cell can be used again.
    assert not any("DW_OP_fbreg" in e for e in held("last", "observed = h + 1"))
    # GDB looks for the entry value of an inlined function's argument in
    # the function that contains it.
    for scope in detail.split("DW_TAG_inlined_subroutine")[1:]:
        assert "DW_OP_entry_value" not in scope.split("DW_TAG_subprogram")[0], scope
    # Neither arm is a place to stop where both run.
    assert not stops("-O2", "return x + (u32)p->set", versions)
    # Before the store that moved, the variable is where the value was.
    (value,), (memory,) = held("local", "if (y & 4)"), held("local", "*p ^= 9")
    assert value.startswith("DW_OP_reg") and "RSP" in memory, (value, memory)
    # Code hoisted out of an inlined loop keeps its scope, not its stop.
    product, _ = instruction(text, "hoisted", r"imull\s")
    assert product not in stops("-O2", "acc ^= table", versions)

if arch == "aarch64":
    _, detail = compile_case(arch, "-O1", versions)
    assert not at(variable(detail, "partial"), min(stops("-O1", "partial = partial * 31 + b", versions)))

if arch == "mips":
    # A pass made the shift. It keeps the state of the place it was made
    # for when the scheduler moves it.
    _, detail = compile_case("mips64", "-O2", versions)
    hash_value = variable(detail, "hash")
    earlier = at(hash_value, min(stops("-O2", "hash = hash * 31 + v4", versions, "mips64")))
    assert earlier and at(hash_value, min(stops("-O2", "(wide >> 32)", versions, "mips64"))) != earlier
