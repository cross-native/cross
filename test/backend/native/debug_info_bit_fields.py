# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check field offsets and read live records on either MIPS byte order."""
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys

cc, mode, target, directory = sys.argv[1:]
work = Path(directory).resolve()
work.mkdir(parents=True, exist_ok=True)
source = Path(__file__).with_suffix(".x")
obj = work / "fields.o"
dump = shutil.which("llvm-dwarfdump")
if mode == "runtime":
    little = target.startswith("mipsel")
    gdb = shutil.which("gdb-multiarch")
    qemu = shutil.which("qemu-system-mipsel" if little else "qemu-system-mips")
    mc = shutil.which("llvm-mc")
    lld = shutil.which("ld.lld")
    if not all((gdb, qemu, mc, lld)):
        sys.exit(77)
elif not dump:
    sys.exit(77)


def run(*args):
    result = subprocess.run(args, text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, timeout=60)
    print(result.stdout, end="")
    result.check_returncode()
    return result.stdout


flags = ["-mabi=o32"] if target.startswith("mips") else []
run(cc, "-target", target, *flags, "-g", "-O2", "-c", source, "-o", obj)
if mode == "structure":
    run(dump, "--verify", obj)
    info = run(dump, "--debug-info", obj)
    records = re.split(r"DW_TAG_(?:structure_type|union_type)", info)[1:]
    expected = {"Native": [0, 5, 32], "Big": [0, 5, 16, 32],
                "Little": [0, 5, 16, 32], "Choice": [0], "Packed": [0, 5, 35, 42]}
    for record in records:
        name = re.search(r'DW_AT_name\s+\("(\w+)"\)', record)[1]
        fields = record.split("NULL")[0]
        assert [int(bit, 0) for bit in re.findall(
            r"DW_AT_data_bit_offset\s+\((\w+)\)", fields)] == expected.pop(name), fields
    assert not expected, expected
else:
    startup = work / "start.o"
    image = work / "fields.elf"
    run(mc, "--filetype=obj", "--triple=" + target, "--mcpu=mips1",
        "--mattr=+noabicalls", source.with_name("debug_info_gdb_start32.s"), "-o", startup)
    script = source.parents[2] / "target/mips/bare.ld"
    run(lld, "-m", "elf32ltsmip" if little else "elf32btsmip",
        "-T", script, startup, obj, "-o", image)
    remote = shlex.join((qemu, "-M", "malta", "-cpu", "24Kf", "-m", "64M", "-bios",
                         "none", "-kernel", str(image), "-display", "none", "-serial",
                         "none", "-monitor", "none", "-no-reboot", "-S", "-gdb", "stdio"))
    commands = ["set confirm off", f"target remote | exec {remote}", "break entry", "continue"]
    for name in ("native_fields", "big_fields", "little_fields", "union_field", "packed_fields"):
        commands.append(f"print {name}.first")
        if name != "union_field":
            commands.extend((f"print {name}.second", f"print (unsigned int) {name}.third"))
        if name in ("big_fields", "little_fields", "packed_fields"):
            commands.append(f"print {name}.fourth")
    # Some QEMU versions close the pipe before GDB finishes sending kill.
    cleanup = "python exec('try:\\n gdb.execute(\"kill\")\\nexcept gdb.error:\\n pass')"
    output = run(gdb, "-batch", "-nx", image,
                 *(arg for command in commands + [cleanup] for arg in ("-ex", command)))
    assert "Breakpoint 1, entry" in output, output
    values = re.findall(r"^\$\d+ = (-?\d+)$", output, re.MULTILINE)
    assert list(map(int, values)) == [19, -257, 357] + [19, -257, 357, 275] * 2 + [19] + [19, -257, 101, 275], output
