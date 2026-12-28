# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Exercise fixed-address and position-independent ELF jump tables."""
from pathlib import Path
import re
import subprocess
import sys

cc, cxx, output = sys.argv[1:]
tests = Path(__file__).resolve().parents[2]
directory = Path(output)
directory.mkdir(exist_ok=True)


def slow(instruction):
    name = "slow-" + instruction
    model = directory / (name + ".xm")
    model.write_text(f'''cpu "{name}" {{
    architecture = "x86-64";
    inherits = "generic";
    instruction "{instruction}" {{ latency = 100; }}
}}
''')
    return ["--model=" + str(model), "-mtune=" + name]


# Only relative dispatch needs a LEA. An expensive jump, on the other
# hand, should keep the comparison ladder even on a fixed-address link.
slow_address = slow("leaq")
for flags, expected in (([], "absolute"), (["-fpie"], "relative"), (["-fpic"], "relative"),
                        (["-fno-fold-memory-operands"], "relative"), (["-fno-jump-tables"], "ladder"),
                        (slow_address, "absolute"), (["-fpie", *slow_address], "ladder"),
                        (slow("jmp"), "ladder"), (["-Os"], "short"), (["-Oz"], "short"),
                        (["-Os", "-fpie"], "relative")):
    cmd = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-O2",
           "-fcheck-machine-writes", *flags, tests / "language/switch/tables.x"]
    asm = subprocess.check_output([*cmd, "-S", "-o", "-"], text=True)
    absolute = re.search(r"jmp\s+\*\.\S+\.jump\.table\.\d+\(,%\w+,8\)", asm)
    if expected == "absolute":
        assert absolute and re.search(r"\.p2align 3\n.*jump\.table\.\d+:\n\s*\.quad ", asm), asm
    elif expected == "short":
        assert re.search(r"movl\s+\.\S+\.jump\.table\.\d+\(,%\w+,4\), %e?(\w+)\n\s*jmp\s+\*%r?\1", asm), asm
        assert re.search(r"\.p2align 2\n.*jump\.table\.\d+:\n\s*\.long [^-\n]+\n", asm), asm
    elif expected == "ladder":
        assert "jump.table" not in asm
    else:
        assert not absolute and re.search(r"\.long .*[-].*jump\.table", asm), asm
    obj, exe = directory / "test.o", directory / "test"
    subprocess.run([*cmd, "-c", "-o", obj], check=True)
    link = "-pie" if "-fpie" in flags or "-fpic" in flags else "-no-pie"
    subprocess.run([cxx, link, "-DCROSS_ENTRY=test_entry", tests / "support/native_entry.cpp",
                    obj, "-o", exe], check=True)
    subprocess.run([exe], check=True)

# A table writes the offset or address back over a dead selector. A live
# one, also as part of a wider value or in a frame home, keeps its bits.
source = Path(__file__).with_name("switch_index.x")
few = ["-ffixed-" + reg for reg in ("rbx", "r12", "r13", "r14", "r15", "rdi", "rsi")]
for level in ("-O1", "-O2", "-Os", "-Oz"):
    for flags in ([], ["-fpie"], ["-fno-register-allocation"], ["-fno-fold-memory-operands"], few):
        subprocess.run([cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-fcheck-machine-writes",
                        level, *flags, "-c", source, "-o", obj], check=True)
        subprocess.run([cxx, "-pie" if "-fpie" in flags else "-no-pie", "-DCROSS_ENTRY=test_entry",
                        tests / "support/native_entry.cpp", obj, "-o", exe], check=True)
        subprocess.run([exe], check=True)

# Cloning a private callee in another function must leave the two
# adjacent cases with a common destination in the dispatch table.
source = Path(__file__).with_name("clone_dispatch.x")
for cloning in (True, False):
    cmd = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-O3",
           "-fcheck-machine-writes", "-fno-eval-calls", source]
    if not cloning:
        cmd.append("-fno-ipa-cp-clone")
    asm = subprocess.check_output([*cmd, "-S", "-o", "-"], text=True)
    assert ("step.const." in asm) == cloning
    assert re.search(r"jump\.table\.\d+:\n(?:\s*\.quad [^\n]+\n){14}", asm)
    subprocess.run([*cmd, "-c", "-o", obj], check=True)
    subprocess.run([cxx, "-no-pie", "-DCROSS_ENTRY=test_entry", tests / "support/native_entry.cpp",
                    obj, "-o", exe], check=True)
    subprocess.run([exe], check=True)
