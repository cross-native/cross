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
