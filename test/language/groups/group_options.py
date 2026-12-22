# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""group_options.py CC WORK: GROUP=-OPTION and options in GROUP=@FILE shape the code and data of their group alone,
and options that shape the whole output are errors there."""
import re
import subprocess
import sys
from pathlib import Path

cc, work = sys.argv[1], Path(sys.argv[2])
work.mkdir(parents=True, exist_ok=True)
for name, text in {
    "shared": """#ifndef STEP
#define STEP 1
#endif
static u32 count;
[[noinline]] u32 bump(u32 times) {
    for (u32 i = 0; i < times; ++i) count += STEP;
    return count;
}
""",
    "app": "u32 bump(u32 times);\nglobal u32 app_bump() { return bump(3); }\n",
    "debug": "u32 bump(u32 times);\nglobal u32 debug_bump() { return bump(3); }\n",
}.items():
    (work / f"{name}.x").write_text(text)


def compile_groups(*arguments):
    return subprocess.run([cc, "-S", "-mprofile=vr4300-o32", "-mmangling=cross", *arguments, "-o", "-"], cwd=work,
                          capture_output=True, text=True)


def bodies(assembly):
    return {m[1]: re.sub(r"\.Lcross\S*|__cross_static_\d+|\s*#.*", "", m[2]) for m in
            re.finditer(r"^\.ent (\S+)\n(.*?)^\.end \1$", assembly, re.M | re.S)}


INPUTS = ["app=app.x", "app=shared.x", "debug=debug.x", "debug=shared.x"]
common = ["-O2", "-mdata-bases=mips-gp"]
(work / "debug.lst").write_text("-O0 -D\nSTEP=7 -mdata-bases=none\ndebug.x shared.x\n")
plain = compile_groups(*common, *INPUTS)
direct = compile_groups(*common, *INPUTS, "debug=-O0", "debug=-DSTEP=7", "debug=-mdata-bases=none")
listed = compile_groups(*common, *INPUTS[:2], "debug=@debug.lst")
for result in (plain, direct, listed):
    assert result.returncode == 0, result.stderr
assert direct.stdout == listed.stdout
before, after = bodies(plain.stdout), bodies(direct.stdout)
app, debug = "__cross_group_app.bump", "__cross_group_debug.bump"
assert set(before) == set(after) == {app, debug, "app_bump", "debug_bump"}, set(before)
# The other group keeps its code; both have the same source.
assert after[app] == before[app] and after["app_bump"] == before["app_bump"]
assert before[debug].replace("debug", "app") == before[app]
assert "%gp_rel" in after[app] and "%gp_rel" not in after[debug] and "%hi" in after[debug]
# -O0 adds in a loop; -O2 multiplies by the constant or steps by it.
assert re.search(r"\b7\b", after[debug]) and not re.search(r"addiu\s\S+,7$", before[debug], re.M)
assert after[debug].count("\n") > 2 * before[debug].count("\n")
# The later option of a group wins, and its own options follow the command's.
assert compile_groups(*common, *INPUTS, "debug=-O0", "debug=-O2").stdout == plain.stdout
assert compile_groups("-O0", "debug=-mdata-bases=none", *INPUTS, "app=-O2", "app=-mdata-bases=mips-gp", "debug=-DSTEP=7").stdout \
    == direct.stdout

for argument in ("-march=mips3", "-mabi=x32", "-c", "-g", "-fpic", "-fwhole-program", "-Wall", "-I.", "-ox.s"):
    result = compile_groups(*INPUTS, f"debug={argument}")
    assert result.returncode and f"option '{argument}' applies to the whole command, not to group 'debug'" in result.stderr, \
        (argument, result.stderr)
unknown = compile_groups(*INPUTS, "debug=-fno-such-thing")
assert unknown.returncode and "no-such-thing" in unknown.stderr, unknown.stderr
empty = compile_groups(*INPUTS, "tool=-O2")
assert empty.returncode and "group 'tool' has options but no input" in empty.stderr, empty.stderr
print("groups keep their options")
