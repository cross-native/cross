# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check that an expensive restore falls back to the ordinary split."""
from pathlib import Path
import re
import subprocess
import sys

cc, cxx, output = sys.argv[1:]
tests = Path(__file__).resolve().parents[2]
source = tests / "middle/call_restores.x"
directory = Path(output)
directory.mkdir(exist_ok=True)
model = directory / "slow.xm"
model.write_text('''cpu "slow-restore" {
    architecture = "x86-64";
    inherits = "generic";
    instruction "leaq" { latency = 9; }
    instruction "movabsq" { issue = 10; }
}
''')
for flags in ([], ["-fno-rematerialize"], ["--model=" + str(model), "-mtune=slow-restore"]):
    cmd = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-O2",
           "-fcheck-machine-writes", "-fno-eval-calls", *flags, source]
    asm = subprocess.check_output([*cmd, "-S", "-o", "-"], text=True)
    for name, recipe in (("read_cells", "leaq"), ("sum", "movabsq")):
        after = re.search(r"\bcall\s+" + name + r".*\n\s*(\w+)", asm)
        assert after and after[1] == ("movq" if flags else recipe), asm
    obj, exe = directory / "test.o", directory / "test"
    subprocess.run([*cmd, "-c", "-o", obj], check=True)
    subprocess.run([cxx, "-DCROSS_ENTRY=test_entry", tests / "support/native_entry.cpp",
                    obj, "-o", exe], check=True)
    subprocess.run([exe], check=True)

# The loop's PHIs can use volatile colors that a private leaf never
# writes. Respect both its declared effect and DIV's implicit high half.
for flags in ([], ["-fno-ipa-ra"], ["-fno-register-allocation"],
              ["-fno-register-allocation", "-fno-peephole2"]):
    cmd = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-O2",
           "-fcheck-machine-writes", "-fno-eval-calls", "-DCHECK_CLOBBER", *flags, source]
    result = subprocess.run([*cmd, "--print-call-interfaces", "-S", "-o", "-"],
                            text=True, capture_output=True, check=True)
    if not flags:
        kept = re.search(r"_quotient\tprivate.*kept=(.*)", result.stderr)[1].split(",")
        assert "r10" in kept and not {"rdx", "r9", "rax", "r11"}.intersection(kept), kept
        assert "divq" in result.stdout
    if "-fno-register-allocation" in flags:
        body = result.stdout.split("\nbytes:\n")[1].split("\n.size ")[0]
        reloads = re.findall(r"movq\s+(-?\d+\(%rsp\)), %rax\s+movzbl\s+[356]\(%rax\)", body)
        assert len(reloads) == (3 if "-fno-peephole2" in flags else 2), body
        assert len(set(reloads)) == 1, body
    subprocess.run([*cmd, "-c", "-o", obj], check=True)
    subprocess.run([cxx, "-DCROSS_ENTRY=test_entry", tests / "support/native_entry.cpp",
                    obj, "-o", exe], check=True)
    subprocess.run([exe], check=True)
