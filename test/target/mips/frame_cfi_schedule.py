# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

from pathlib import Path
import re
import subprocess
import sys


def run(*args):
    return subprocess.check_output(args, text=True)


def function(assembly, name):
    return re.search(rf"<{name}>:\n([^\n]+\n)+", assembly)[0]


def row_before(rows, pc):
    return next(row for address, row in reversed(rows) if address <= pc)


cc, source, output = sys.argv[1:]
output = Path(output)
output.mkdir(parents=True, exist_ok=True)
for profile in ("vr4300-o32", "r3000-o32"):
    switches = ("-O2", "-fno-shrink-wrap", "-fno-eval-calls", f"-mprofile={profile}")
    def bundles(*flags):
        return subprocess.run([cc, "-S", "-g", *switches, *flags,
                               "--print-machine-after=bundle-fixed-delay-slots", source,
                               "-o", str(output / f"{profile}.s")],
                              capture_output=True, text=True, check=True).stderr

    scheduled = bundles()
    assert re.search(r"^  return [^\n]*\n    delay-slot \$sp:i32 = mips\.frame\.adjust ",
                     scheduled, re.M), scheduled
    fixed = bundles("-fno-delayed-branch")
    for transfer in (r"conditional-branch ", r"(?:[^\n]+ = )?call @mix"):
        assert re.search(rf"^  {transfer}[^\n]*\n    delay-slot mips\.nop$", fixed, re.M), fixed

    obj = output / f"{profile}.o"
    run(cc, "-c", "-g", *switches, source, "-o", obj)
    assert "No errors." in run("llvm-dwarfdump", "--verify", obj)
    assembly = run("llvm-objdump", "-d", "--no-show-raw-insn", obj)
    dwarf = run("llvm-dwarfdump", "--debug-frame", obj)
    rows = [(int(pc, 16), row)
            for pc, row in re.findall(r"^  (0x[0-9a-f]+): (CFA=[^\n]+)", dwarf, re.M)]

    # The saved location takes effect after the store executes on both edges.
    branch = function(assembly, "frame_branch")
    slot = re.search(r":\s+b(?:eq|ne)z\s+[^\n]+, 0x([0-9a-f]+)[^\n]*\n"
                     r"\s*([0-9a-f]+):\s+sw\s+\$ra, [^\n]+\(\$sp\)", branch)
    assert slot, f"{profile}: the branch slot must store the return address\n{branch}"
    target_pc, save_pc = (int(value, 16) for value in slot.groups())
    assert "RA_64=" not in row_before(rows, save_pc), (profile, dwarf)
    after_save = row_before(rows, save_pc + 4)
    assert "RA_64=[CFA-" in after_save, (profile, dwarf)
    assert row_before(rows, target_pc) == after_save, (profile, dwarf)

    # The stack adjustment covers the load latency and the save fills the slot.
    guard = function(assembly, "frame_guard")
    scheduled_guard = re.search(
        r"([0-9a-f]+):\s+lw\s+[^\n]+\n"
        r"\s*[0-9a-f]+:\s+addiu\s+\$sp, \$sp, -0x[^\n]+\n"
        r"\s*[0-9a-f]+:\s+b(?:eq|ne)z\s+[^\n]+, 0x([0-9a-f]+)[^\n]*\n"
        r"\s*([0-9a-f]+):\s+sw\s+\$ra, [^\n]+\(\$sp\)", guard)
    assert scheduled_guard, (profile, guard)
    load_pc, target_pc, save_pc = (int(value, 16) for value in scheduled_guard.groups())
    assert row_before(rows, load_pc) == "CFA=SP_64", (profile, dwarf)
    assert "RA_64=" not in row_before(rows, save_pc), (profile, dwarf)
    assert row_before(rows, target_pc) == row_before(rows, save_pc + 4), (profile, dwarf)

    # The following load already sees RA in its register. The return slot
    # still runs with the frame allocated.
    epilogue = function(assembly, "frame_return")
    restored = re.search(r"([0-9a-f]+):\s+lw\s+\$ra, [^\n]+\(\$sp\)\n"
                         r"\s*[0-9a-f]+:\s+lw\s+\$(?:2|v0), ", epilogue)
    assert restored, f"{profile}: the restore must precede the result load\n{epilogue}"
    restore_pc = int(restored[1], 16)
    assert "RA_64=[CFA-" in row_before(rows, restore_pc), (profile, dwarf)
    assert "RA_64=" not in row_before(rows, restore_pc + 4), (profile, dwarf)
    leaving = re.search(r"([0-9a-f]+):\s+jr\s+\$ra\n"
                        r"\s*[0-9a-f]+:\s+addiu\s+\$sp, \$sp, 0x", epilogue)
    assert leaving, f"{profile}: the return slot must release the stack\n{epilogue}"
    release_pc = int(leaving[1], 16) + 4
    assert re.match(r"CFA=SP_64\+\d+", row_before(rows, release_pc)), (profile, dwarf)
