# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check that optimized loop copies describe the variables in their own ranges."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

cc, arch, directory = sys.argv[1:]
dump = shutil.which("llvm-dwarfdump")
if not dump:
    sys.exit(77)
work = Path(directory)
work.mkdir(exist_ok=True, parents=True)
source = Path(__file__).with_suffix(".x")
obj = work / "copies.o"
target = {
    "x86_64": ["-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi"],
    "aarch64": ["-target", "aarch64-none-elf"],
    "mips": ["-mprofile=vr4300-o32"],
}


def compile_variables(unit, output, flags):
    subprocess.run([cc, "-c", "-g", *flags, *target[arch], unit, "-o", output], check=True)
    subprocess.run([dump, "--verify", output], check=True)
    info = subprocess.check_output([dump, "--debug-info", output], text=True)
    functions = {}
    for function in info.split("DW_TAG_subprogram")[1:]:
        name = re.search(r'DW_AT_name\s+\("(.*?)"\)', function)[1]
        variables = {}
        for child in re.split(r"DW_TAG_variable|DW_TAG_formal_parameter", function.split("NULL")[0])[1:]:
            variable = re.search(r'DW_AT_name\s+\("(.*?)"\)', child)[1]
            variables[variable] = child
        functions[name] = variables
    return functions


functions = compile_variables(source, obj, ["-O3", "-fpeel-loops", "-funroll-loops",
                                            "-fpeel-limit=300", "-fno-eval-calls"])
for step in (1, 2, 3):
    assert f"DW_OP_constu 0x{step}, DW_OP_stack_value" in functions["peeled"]["step"], step
for function, variable in (("unrolled", "total"), ("unrolled", "step"),
                           ("packed", "step"), ("threaded", "value")):
    assert "DW_AT_location" in functions[function][variable], (function, variable)

# The jump thread that skips the reduction loop's first test copies pick.
threaded = compile_variables(source.parents[2] / "middle/jump_threading_codegen.x",
                             work / "threaded.o", ["-O2", "-fthread-jumps-limit=64"])
assert "DW_AT_location" in threaded["release"]["pick"]

line = 1 + source.read_text().split("\n").index("        sum += step * scale;")
text = subprocess.check_output([cc, "-S", "-g", "-O2", "-fno-unroll-loops", *target[arch], source, "-o", "-"], text=True)
body = re.search(r"^carried:\n(.*?)^\.(size|end)\s+carried\b", text, re.M | re.S)[1]
rows = re.split(r"^\s*\.loc\s+\d+\s+(\d+).*$", body, flags=re.M)
code = [row for at, row in zip(rows[1::2], rows[2::2]) if int(at) == line for row in re.findall(r"^\t[a-z].*", row, re.M)]
assert len(code) == 1, code
