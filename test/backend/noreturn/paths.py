# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Incoming saves, transitive clobbers, and tail calls on mixed paths."""
from pathlib import Path
import re
import subprocess
import sys

cc, arch = sys.argv[1:]
source = Path(__file__).parent
flags, saves, jump = {
    "mips": (["-mprofile=vr4300-o32", "-DMIPS=1"],
             [r"sw\s+\$ra,", r"sw\s+\$s3,", r"sdc1\s+\$f20,"], "j"),
    "aarch64": (["-target", "aarch64-none-elf", "-DARM=1"],
                [rf"st[rp] [^\n]*\b{reg}," for reg in ("x19", "x30", "d8")], "b"),
    "x86_64": (["-target", "x86_64-unknown-linux-gnu"],
               [rf"(?:pushq|movq)\s+%{reg}\b" for reg in ("r12", "r13")], "jmp"),
}[arch]


def compile_unit(name, *extra, error=None):
    command = [cc, "-S", "-O2", "-fomit-frame-pointer", "-fno-reorder-blocks-and-partition", *flags, *extra, source / name, "-o", "-"]
    result = subprocess.run(command, text=True, capture_output=True)
    if error:
        assert result.returncode and error in result.stderr, (command, result.stderr)
    else:
        assert not result.returncode, (command, result.stderr)
    return result.stdout


for mode in ([], ["-fno-elide-noreturn-saves"], ["-funwind-model=platform"], ["-funwind-tables"]):
    text = compile_unit("paths.x", *mode)
    for name in ("branch", "both", "run_first"):
        body = text.split(f"\n{name}:")[1].split(f".size {name},")[0]
        assert "abandon" in body and (name == "branch" or "ordinary" in body), body
        for pattern in saves:
            assert bool(re.search(pattern, body)) == (bool(mode) or name == "both"), (mode, pattern, body)
    assert re.search(rf"\b{jump}\s+final_step\b", text), text
    if arch != "aarch64":
        body = text.split("\npinned:")[1].split(".size pinned,")[0]
        # A local copy of the current value around the call is independent
        # of the incoming save in the prologue.
        save = r"pushq\s+%r12\b" if arch == "x86_64" else saves[1]
        assert "leave" in body and bool(re.search(save, body)) == bool(mode), (mode, body)

if arch == "mips":
    for flags_extra in ([], ["-DPUBLIC"], ["-fno-ipa-ra"], ["-fno-elide-noreturn-saves"], ["-funwind-model=platform"]):
        text = compile_unit("tail.x", *flags_extra)
        assert re.search(r"\bj\s+(?:__cross_group_)?advance\b", text), text
    compile_unit("context.x", "-DWRONG_REGISTER", error="the naked interface in 'a0'")
    compile_unit("context.x", "-DWRONG_RESOURCE", error="unknown target resource in clobber")

compile_unit("stable.x", "-DBAD_OUTPUT", error="returns_twice requires only 'in' parameters")

# Both a generic instance and a global internalized by whole-program
# compilation keep their declared interface, even with their bodies visible.
result = subprocess.run([cc, "-S", "-O2", *flags, "-fwhole-program", "-fno-eval-calls",
                         "--print-call-interfaces", source / "stable.x", "-o", "-"],
                        text=True, capture_output=True, check=True)
assert result.stderr.count("\tfixed\treason=returns-twice\t") == 2, result.stderr
