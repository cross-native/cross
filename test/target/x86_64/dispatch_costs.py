# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check indexed address costs, branch predicates and guarded computation."""
from pathlib import Path
import re
import subprocess
import sys

cc, cxx, output, abi = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
runner = source.parents[2] / "support/native_entry.cpp"
directory = Path(output)
directory.mkdir(parents=True, exist_ok=True)
args = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=" + abi,
        "-fno-eval-calls", "-fcheck-machine-writes"]

for flags in (["-O2"], ["-O3"], ["-O3", "-fno-schedule-insns2"],
              ["-O2", "-fno-machine-combine"], ["-O2", "-fno-fold-memory-operands"],
              ["-O2", "-fno-peephole2"], ["-O2", "-fno-shrink-wrap"], ["-O2", "-fno-optimize-sibling-calls"],
              ["-O2", "-fno-compare-branch-fusion"], ["-O2", "-fno-register-allocation"],
              ["-O2", "-fno-move-loop-invariants"],
              ["-O2", "-fno-move-loop-invariants", "-fthread-jumps-limit=0"],
              ["-Os"], ["-Oz"]):
    asm = subprocess.check_output([*args, *flags, "-S", source, "-o", "-"], text=True)

    def body(name):
        return asm.split("\n" + name + ":\n", 1)[1].split(".size " + name + ",", 1)[0]

    if len(flags) == 1 and flags[0] in ("-O2", "-O3"):
        assert "imul" not in body("offset") and body("offset").count("leaq") == 2, body("offset")
        assert not re.search(r"\bset\w+", body("lookup")), body("lookup")
        assert re.search(r"cmpb\s+\$29, 16\(", body("lookup")), body("lookup")
        assert "movzbl" in body("observed"), body("observed")
        assert "movzbl" in body("retain"), body("retain")
        for name, condition in (("present", "setne"), ("absent", "sete"),
                                ("different", "setne")):
            assert re.findall(r"\bset\w+", body(name)) == [condition], body(name)
        # Exit-only values should give up their registers before
        # the loop counter needs a save and reload on every call.
        before, after = body("accumulate").split("call\tadjust", 1)
        assert "(%rsp)" not in before.rstrip().splitlines()[-1], body("accumulate")
        assert "(%rsp)" not in after.splitlines()[1], body("accumulate")
    if flags == ["-O2"]:
        if abi != "ms_abi":
            # The opcode fetch and jump need no frame access. The MS
            # convention has enough preserved registers to avoid this trial.
            blocks = re.split(r"(?m)^\.L[^:]*:\s*$", body("interpret"))
            header, = [block for block in blocks if re.search(r"jmp\s+\*", block)]
            assert "movzbl" in header and "(%rsp)" not in header, header
        for name in ("parallel", "dispatch"):
            assert "movl" not in body(name), body(name)
        wide = body("biased_word")
        assert "movslq" in wide and "8(%" in wide and "addq" not in wide, wide
        narrow = body("halfword")
        assert ",2)" in narrow and "movslq" not in narrow and "shll" not in narrow, narrow
        leaf = asm.split("_pick:\n", 1)[1].split(".size ", 1)[0]
        assert not re.search(r"movq\s+%\w+, %\w+", leaf), leaf
    if flags[0] == "-O2" and "-fno-register-allocation" not in flags:
        if len(flags) == 1 or "-fno-machine-combine" in flags:
            folded = re.search(r"movslq\s+\d*\(", body("advance"))
            assert bool(folded) == (len(flags) == 1), body("advance")
            assert ("setne" in body("merge_bits")) == (len(flags) > 1), body("merge_bits")
        if len(flags) == 1 or "-fno-fold-memory-operands" in flags:
            indirect = re.search(r"jmp\s+\*\S*\(", body("walk"))
            assert bool(indirect) == (len(flags) == 1), body("walk")
        if len(flags) == 1 or "-fno-peephole2" in flags:
            first_mask = body("move_pair").split("andl", 1)[1].splitlines()
            assert first_mask[1].strip().startswith("movl") == (len(flags) > 1), body("move_pair")
        if "-fno-move-loop-invariants" in flags:
            # Keep the table address inside the repeated dispatch. The entry
            # runs once and jumps to the first one.
            expected = 1 if "-fthread-jumps-limit=0" in flags else 2
            assert len(re.findall(r"jmp\s+\*", body("walk"))) == expected, body("walk")
            assert len(re.findall(r"jmp\s+\*\w+_steps\(", body("walk"))) == expected, body("walk")
        if len(flags) == 1 or "-fno-optimize-sibling-calls" in flags:
            callback = body("forward")
            assert bool(re.search(r"jmp\s+\*%", callback)) == (len(flags) == 1), callback
            assert re.search(r"call\s+\*", body("local")), body("local")
        path = body("route")
        assert "call\tread_next" in path and "%rsp" in path, path
        if "-fno-optimize-sibling-calls" in flags:
            assert "call\ttriple" in path, path
        else:
            assert "jmp\ttriple" in path, path
            # The Microsoft ABI reserves stack argument space.
            framed = abi == "ms_abi" or "-fno-shrink-wrap" in flags
            assert ("%rsp" in path.split("jmp\ttriple")[0]) == framed, path
    if "-fno-machine-combine" in flags:
        assert "imul" in body("offset"), body("offset")
    if "-fno-fold-memory-operands" in flags:
        assert "movzbl" in body("lookup"), body("lookup")
    if flags[0] == "-O3":
        entry = re.split("cmpl|testl", body("choose"))[0]
        assert "andl" not in entry and "leaq" not in entry, body("choose")

    obj, exe = directory / "probe.o", directory / "probe"
    subprocess.run([*args, *flags, "-c", source, "-o", obj], check=True)
    subprocess.run([cxx, "-no-pie", "-DCROSS_ENTRY=test_entry", runner, obj, "-o", exe], check=True)
    subprocess.run([exe], check=True)

# The hot arm calls a private helper. The other arm crosses two calls
# with no preservation summary. Force pressure on the dispatch state.
fixture = source.parents[1] / "aarch64/codegen/dispatch_split.x"
callee = directory / "tick.x"
callee.write_text('''global u32 tick(u32 x) { return x >> 1u32; }
global u32 fold(u32 x, u32 y, u32 z) { return (x + y) ^ z; }
global u32 test_main();
[[abi("sysv_abi")]] global i32 test_entry() { return (i32)test_main(); }
''')
model = directory / "slow-issue.xm"
model.write_text('''cpu "slow-issue" {
    architecture = "x86-64";
    inherits = "generic";
    instruction "movq" { issue = 5; }
}
''')
pressure = ["-ffixed-r12", "-ffixed-r13", "-ffixed-r14"]
if abi == "ms_abi":
    pressure += ["-ffixed-r15", "-ffixed-rbp"]
stub = directory / "tick.o"
subprocess.run([*args, "-O2", "-c", callee, "-o", stub], check=True)
for flags in ([], ["-fno-ipa-ra"], ["-fno-register-allocation"],
              [f"--model={model}", "-mtune=slow-issue"]):
    command = [*args, "-O2", *pressure, *flags]
    asm = subprocess.check_output([*command, "-S", fixture, "-o", "-"], text=True)
    loop = body("process")
    if not flags:
        # A spilled label array is an object, even in a memory-indirect jump.
        assert re.search(r"jmp\s+\*\w+_steps\(,%\w+,8\)", loop), loop
        # Only the unmodeled calls on the fallback need a split. They share it.
        saves = re.findall(r"movq\s+%\w+, \d+\(%rsp\)\n\s*call\s+tick", loop)
        reloads = re.findall(r"call\s+tick.*\n\s*movq\s+\d+\(%rsp\)", loop)
        assert len(saves) == len(reloads) == 1, loop
    subprocess.run([*command, "-c", fixture, "-o", obj], check=True)
    subprocess.run([cxx, "-no-pie", "-DCROSS_ENTRY=test_entry", runner, obj, stub, "-o", exe], check=True)
    subprocess.run([exe], check=True)

# A stack reload on the path to the opcode load delays every dispatch.
# Keep both address inputs in registers despite the calls in the arms.
fixture = source.with_name("dispatch_stream.x")
for extra in ([], ["-ffixed-r12", "-ffixed-r13", "-ffixed-r14"]):
    command = [*args, "-O3", *extra]
    asm = subprocess.check_output([*command, "-S", fixture, "-o", "-"], text=True)
    # A fallthrough into a dispatch target must allow both updated
    # pointers to live in registers across the indirect jump.
    assert "(%rsp)" not in body("mixed"), body("mixed")
    # Two nested points can still travel as one packed value.
    assert "%xmm" in body("copy_bounds"), body("copy_bounds")
    # Tail padding does not turn a byte field into a word store.
    assert "%xmm" in body("copy_padded"), body("copy_padded")
    # Duplicate both words without a wide read after separate writes.
    assert "%xmm" not in body("duplicate"), body("duplicate")
    loop = body("scan")
    if abi == "sysv_abi" and not extra:
        header, jump, _ = loop.partition("jmp\t*")
        header = header.rsplit(":\n", 1)[-1]
        assert jump and re.search(r"movl\s+\(%\w+,%\w+,4\),", header), loop
        assert "(%rsp)" not in header, header
    subprocess.run([*command, "-c", fixture, "-o", obj], check=True)
    subprocess.run([cxx, "-no-pie", "-DCROSS_ENTRY=test_entry", runner, obj, stub, "-o", exe], check=True)
    subprocess.run([exe], check=True)

# Keep the frequently used table in a register across both dispatch forms.
fixture = directory / "pressure.x"
fixture.write_text((source.parents[2] / "backend/native/dispatch_pressure.x").read_text() +
                   '\n[[abi("sysv_abi")]] global i32 run_pressure() { return (i32)test_entry(); }\n')
for level in ("-Os", "-Oz"):
    for allocate in (True, False):
        command = [*args, level, "-fregister-allocation" if allocate else "-fno-register-allocation"]
        asm = subprocess.check_output([*command, "-S", fixture, "-o", "-"], text=True)
        for name in ("indirect", "selection"):
            loop = body(name)
            assert re.search(r"jmp\s+\*", loop), loop
            assert len(re.findall(r"call\s+fold\b", loop)) == 2, loop
            limit = 14 if abi == "ms_abi" else 18
            assert (loop.count("(%rsp)") <= limit) == allocate, loop
        subprocess.run([*command, "-c", fixture, "-o", obj], check=True)
        subprocess.run([cxx, "-no-pie", "-DCROSS_ENTRY=run_pressure", runner, obj, "-o", exe], check=True)
        subprocess.run([exe], check=True)

# A latch PHI that forwards a spilled accumulator can use its home
# directly. Reloading the two unchanged values on each arm adds more
# than 30 stack references across the switch.
fixture = source.with_name("phi_homes.x")
for opts in (["-O2"], ["-O2", "-fno-cprop-registers"],
             ["-O2", "-fno-fold-memory-operands"], ["-Os"]):
    flags = [*args, *opts]
    asm = subprocess.check_output([*flags, "-S", fixture, "-o", "-"], text=True)
    path = body("update")
    # The counter feeds itself directly. Its old value dies at the
    # increment, so the add can update its register or the backedge
    # home in place.
    if len(opts) == 1:
        assert re.search(r"addq\s+\$7, (?:-?\d*\(%rsp\)|%\w+)$", path, re.M), path
    elif "-fno-fold-memory-operands" in opts:
        assert not re.search(r"addq\s+\$7, -?\d*\(%rsp\)", path), path
    if opts == ["-Os"]:
        # The byte load leaves the high bits of the selector clear.
        assert "movzbl" in path and not re.search(r"movzbl\s+%", path), path
    if opts == ["-O2"]:
        assert re.search(r"jmp\s+\*", path) and path.count("(%rsp)") < 35, path
        # Test directly on the word result before widening on the call path.
        narrow = body("flag_paths")
        assert re.search(r"andw[^\n]*\n\s*testb\s+\$4,", narrow), narrow
        store = body("store_low")
        assert not re.search(r"movl\s+%\w+, (%\w+)\n\s*movq[^\n]*rsp[^\n]*\n\s*movl\s+\1,", store), store
    subprocess.run([*flags, "-c", fixture, "-o", obj], check=True)
    subprocess.run([cxx, "-no-pie", "-DCROSS_ENTRY=test_entry", runner, obj, "-o", exe], check=True)
    subprocess.run([exe], check=True)
