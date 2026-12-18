# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""gdb names functions by their namespaces: backtraces, breakpoints on every
inlined copy, and expressions. An external declaration keeps its link name."""
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys

cc, directory = sys.argv[1:]
work = Path(directory).resolve()
work.mkdir(parents=True, exist_ok=True)
gdb, gcc, dump = map(shutil.which, ("gdb", "gcc", "llvm-dwarfdump"))
if platform.machine() != "x86_64" or platform.system() != "Linux" or not (gdb and gcc and dump):
    sys.exit(77)


def run(*args):
    result = subprocess.run(args, text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, timeout=60)
    print(result.stdout, end="")
    result.check_returncode()
    return result.stdout


obj = work / "names.o"
run(cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-O1", "-g",
    "-c", Path(__file__).with_suffix(".x"), "-o", obj)
info = run(dump, "--debug-info", obj)
assert re.search(r'DW_AT_linkage_name\t\("report"\)\n[^\n]*DW_AT_declaration', info), info
assert info.count("DW_AT_linkage_name") == 1, info

harness = work / "harness.c"
harness.write_text("int entry(int);\n"
                   "__attribute__((noinline)) int report(int x) { return x * 2; }\n"
                   "int main(void) { return entry(3) != 7; }\n")
image = work / "names.elf"
run(gcc, "-g", harness, obj, "-o", image)
commands = ["set debuginfod enabled off", "break a::b::f", "run", "bt",
            "print a::b::f", "continue"]
output = run(gdb, "-nx", "-batch", image,
             *(arg for command in commands for arg in ("-ex", command)))
assert re.search(r"Breakpoint 1 at [^\n]*\(2 locations\)", output), output
assert re.search(r"\n#0 +a::b::f \(x=3\) at [^\n]*debug_info_names\.x:6\n"
                 r"#1 +[^\n]*entry \([^\n]*\) at [^\n]*debug_info_names\.x:12\n", output), output
assert re.search(r"\n\$1 = \{void \(i32\)\} 0x[0-9a-f]+ <a::b::f\(i32\)>\n", output), output
assert "exited normally" in output, output
