# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

from pathlib import Path
import re
import shutil
import subprocess
import sys

cc, work, *inputs, test_arch = sys.argv[1:]
work = Path(work)
work.mkdir(parents=True, exist_ok=True)


def run(*args, success=True):
    result = subprocess.run(args, cwd=work, text=True, capture_output=True)
    assert (result.returncode == 0) == success, (args, result.stderr)
    return result.stdout if success else result.stderr


def write(name, text):
    (work / name).write_text(text)


mapping = "-ffile-prefix-map=generator/=mapped/"
if test_arch == "prepare":
    write("part.h", '''#line 008 "generator/header.def"
#pragma once
global const u8 header_file[] = FILE_AT_USE;
global i32 header_line = LINE_AT_USE;
''')
    write("main.x", '''#define LINE_AT_USE $::source::line
#define FILE_AT_USE $::source::file
#define MARK(n) n "generator/main.def"
# line MARK(041)
global i32 first_line = $::source::line;
global const u8 first_file[] = $::source::file;
#if $::has_include("part.h")
#include "part.h"
#include "part.h"
#endif
global i32 after_include = LINE_AT_USE;
#if 0
#line malformed (
#endif
#line \\
010
global const u8 retained_file[] = FILE_AT_USE;
global i32 reset_line = LINE_AT_USE;
''')

    expanded = run(cc, "-E", mapping, "main.x", "-o", "-")
    for declaration in ('first_line = 41;', 'first_file[] = "mapped/main.def";',
                        'header_file[] = "mapped/header.def";', 'header_line = 10;',
                        'after_include = 47;', 'retained_file[] = "mapped/main.def";',
                        'reset_line = 11;'):
        assert expanded.count(declaration) == 1, expanded

    assert run(cc, "-M", "-MT", "result", "main.x").split() == ["result:", "main.x", "part.h"]

    # Saving a single-input -E stream with either suffix preserves its code.
    write("saved.x", expanded)
    write("saved.i", expanded)
    sys.exit(0)

(input_dir,) = inputs
for name in ("main.x", "part.h", "saved.x", "saved.i"):
    shutil.copyfile(Path(input_dir) / name, work / name)
targets = {
    "x86_64": ("-target", "x86_64-unknown-linux-gnu"),
    "aarch64": ("-target", "aarch64-none-elf"),
    "mips": ("-mprofile=vr4300-o32",),
}


def object_bytes(name):
    output = name + ".o"
    run(cc, "-c", *targets[test_arch], mapping, name, "-o", output)
    return (work / output).read_bytes()


assert object_bytes("saved.x") == object_bytes("main.x") == object_bytes("saved.i")
if test_arch != "x86_64":
    sys.exit(0)

# A presumed name can span units. Each definition still binds its own static.
for index in (1, 2):
    write(f"unit{index}.x", f'''#line 100 "shared.def"
static i32 value = {index};
#line 300 "other.def"
global i32 read{index}() {{ return value; }}
''')
run(cc, "-c", "unit1.x", "unit2.x", "-o", "units.o")
write("outside.x", '#line 100 "shared.def"\nglobal i32 leak() { return value; }\n')
assert "shared.def:100:" in run(cc, "-S", "unit1.x", "outside.x", success=False)

write("bad.x", '''#line 70 "generator/bad.def"
#define LONG 1234567
global i32 broken = LONG + missing;
''')
message = run(cc, "-S", mapping, "bad.x", success=False)
assert "generator/bad.def:71:28: error:" in message, message
assert "global i32 broken = LONG + missing;\n" in message, message

write("comment.x", '#line 80 "comment.def"\n/*')
assert "comment.def:80:1: error:" in run(cc, "-E", "comment.x", success=False)

write("range.x", '#line 2147483647\nglobal i32 last = $::source::line;\n')
assert "last = 2147483647;" in run(cc, "-E", "range.x", "-o", "-")
for operand in ("", "0", "2147483648", "999999999999999999999", "-1", "+2", "0x11",
                "10u", "1 2", '12 "a" "b"', '3 "unterminated'):
    write("invalid.x", f'#line 9 "invalid.def"\n#line {operand}\n')
    error = run(cc, "-E", "invalid.x", success=False)
    assert "invalid.def:9:1: error: #line" in error, (operand, error)

write("debug.x", '''#line 80 "generator/debug.def"
global i32 increment(i32 n) {
    return n + 1;
}
''')
run(cc, "-target", "x86_64-unknown-linux-gnu", "-O0", "-g", "-c", mapping, "debug.x", "-o", "debug.o")
table = run("llvm-dwarfdump", "--debug-line", "debug.o")
assert '"mapped"' in table, table
file_entry = re.search(r'file_names\[\s*(\d+)\]:\s+name: "debug.def"', table)
assert file_entry, table
assert re.search(rf"^0x\w+\s+81\s+\d+\s+{file_entry[1]}\s", table, re.M), table

# A continued directive counts physical newlines. The token's written
# position also survives splicing, argument prescan and replacement rescan.
write("continued.x", r'''#define AT $::source::line
#define ID(x) x
#line 40 "path//with space.def"
global i32 a = \
AT;
global i32 b = ID(
    AT);
#line \
AT
global i32 c = AT;
global const u8 file[] = $::source::file;
''')
text = run(cc, "-E", "continued.x", "-o", "-")
for fragment in ("a = 41;", "b = 43;", "c = 45;", 'file[] = "path//with space.def";'):
    assert fragment in text, text

write("asset.x", '#line 9 "virtual/grammar"\nstatic const u8 data[] = $::embed("part.h");\n')
assets = run(cc, "-M", "-MT", "asset", "asset.x")
assert "part.h" in assets and "virtual" not in assets, assets

write("end.x", '#line 10 "first.def"\nglobal i32 unfinished(\n#line 55 "last.def"\n')
message = run(cc, "-S", "end.x", success=False)
assert "last.def:55:1: error:" in message, message

write("marked.i", r'''#line 3 "a\"b.def"
#line 60
global i32 problem = unknown;
''')
assert 'a"b.def:60:' in run(cc, "-S", "marked.i", success=False)

write("unnamed.x", '#line 23 ""\nglobal i32 line() { return $::source::line; }\n')
run(cc, "-target", "x86_64-unknown-linux-gnu", "-g", "-c", "unnamed.x", "-o", "unnamed.o")
table = run("llvm-dwarfdump", "--debug-line", "unnamed.o")
entry = re.search(r'file_names\[\s*(\d+)\]:\s+name: ""', table)
assert entry and re.search(rf"^0x\w+\s+23\s+\d+\s+{entry[1]}\s", table, re.M), table
