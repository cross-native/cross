# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Editing the first primary input must preserve the second input's cells and rows."""
from pathlib import Path
import re
import subprocess
import sys

cc, target, directory = sys.argv[1:]
work = Path(directory)
work.mkdir(parents=True, exist_ok=True)
elf = "apple" not in target and "windows" not in target
managed = not target.startswith("aarch64")
raw = target.startswith("x86_64")

def functions(name):
    code = f"global uptr {name}_sink;\n" if managed else ""
    result = f"$::patch(23u32, {name}_sink)" if managed else "23u32"
    code += f"global u32 {name}() {{ return {result}; }}\n"
    if raw:
        code += (f"global uptr {name}_raw_sink;\n"
                 f'[[naked]] global void {name}_raw(out u64 r "rax") {{\n'
                 f"    $::_movabs(r, $::patch(57u64, {name}_raw_sink)); $::_ret();\n}}\n")
    return code

(work / "second.x").write_text(functions("second") +
    '#line 31 "included.x"\nglobal u32 included() { return 7; }\n'
    '#line 41 "second.x"\nglobal void boundary() {}\n')

def compile_case(extra):
    first = "global void first() {}\n"
    if extra:
        first += '#line 10 "added.x"\n' + functions("added")
    (work / "first.x").write_text(first)
    inputs = ["g=first.x", "g=second.x"] if elf else ["first.x", "second.x"]
    for mode, out in [("-S", "unit.s"), ("-c", "unit.o")]:
        subprocess.run([cc, "-g", "-O0", "-target", target, mode, *inputs, "-o", out],
                       cwd=work, check=True)
    listing = (work / "unit.s").read_text()
    prefix = "_" if "apple" in target else ""
    body = listing.split(f"\n{prefix}second:\n", 1)[1].split(f"\n{prefix}boundary:\n", 1)[0]
    files = dict(re.findall(r'^\.file (\d+) "([^"]+)"$', listing, re.M))
    rows = re.findall(r'^\.loc (\d+) ', body, re.M)
    assert rows and all(files.get(index) == "second.x" for index in rows), (target, rows)
    key = re.search(r"^(\.Lcross\.file\.[a-f0-9]+) \.loc 31 ", body, re.M)
    assert key, f"{target}: missing row for included.x"
    macro = re.search(r"^\.macro " + re.escape(key[1]) + r" [^\n]+\n\\op (\d+) ", listing, re.M)
    assert macro and files.get(macro[1]) == "included.x", target
    return body

before = compile_case(False)
after = compile_case(True)
assert before == after, f"{target}: editing first.x changed code, patch labels or rows in second.x"
private = "L" if "apple" in target else ".L"
patch = "^" + re.escape(private + "cross.patch.")
if managed:
    assert re.search(patch + r'value\.\d+\.end:', after, re.M), target
if raw:
    assert re.search(patch + r'\d+\.end:', after, re.M), target
