# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check load placement, the two uses of a comparison and the optimization switches."""

from pathlib import Path
import re
import subprocess
import sys
import tempfile


def compile_case(*flags):
    result = subprocess.run([sys.argv[1], "-S", "-fno-eval-calls", *flags,
                             "--print-machine-after=selection", Path(__file__).with_suffix(".x"),
                             "-o", "-"], capture_output=True, text=True, check=True)

    def asm(name):
        return result.stdout.split(f"\n{name}:\n", 1)[1].split(f".size {name},", 1)[0]

    def machine(name):
        return result.stderr.split(f"function {name}\n", 1)[1].split("# Machine IR", 1)[0]

    return asm, machine


def check(target, *flags):
    asm, machine = compile_case(*flags)
    follow = asm("follow")
    choose = machine("choose")
    blocks = re.split(r"^bb\d+ ", choose, flags=re.M)
    loads = [block.count(" load") for block in blocks if " load" in block]
    assert sorted(loads) == [1, 2], (flags, loads)
    assert any(block.count(".phi ") == 2 and " load" not in block for block in blocks), flags
    assert machine("changed").count(" load") == 3, flags
    assert machine("observed").count(" load side-effects") == 3, flags

    _, disabled = compile_case(*flags, "-fno-tree-pre")
    assert any(".phi " in block and " load" in block for block in
               re.split(r"^bb\d+ ", disabled("choose"), flags=re.M)), flags

    if target == "x86":
        value, pointer = r"cmov(?:a|b|ae|be)l", r"cmov(?:a|b|ae|be)q"
        assert "movzwl\t4(" in follow and "movzwl\t6(" in follow, flags
        for name in ("follow", "visits", "slot", "insert"):
            assert re.search(value, asm(name)), (flags, name)
        for name in ("slot", "insert"):
            assert re.search(pointer, asm(name)), (flags, name)
        assert not re.search(value, asm("patch")) and "cmov" not in asm("boundary"), flags
        assert asm("sift").count("cmov") == asm("choose").count("cmov") == 2, flags
        off, _ = compile_case(*flags, "-fno-compare-select-fusion")
        assert not re.search(value, off("follow") + off("insert")), flags
        for disable in ("-Os", "-Oz", "-fno-if-conversion", "-fno-machine-combine"):
            other, _ = compile_case(*flags, disable)
            assert not re.search(value, other("follow") + other("insert")), (flags, disable)
        narrow, _ = compile_case(*flags, "-mtune=bonnell")
        assert re.search(r"sbbq\s+(%\w+), \1\n\s+movzwl\s+6\(%\w+,\1,2\)", narrow("follow")), flags
        assert narrow("follow").count("cmpl") == 1, flags
        assert re.search(pointer, narrow("insert")) and not re.search(value, narrow("insert")), flags
    elif target == "mips":
        assert re.search(r"\bbeq\s+[^\n]+\n\s+sltu\s+", follow), flags
        assert re.search(r"\bbnel\s+[^\n]+\n\s+sll\s+", follow), flags
    else:
        assert follow.count("cmp ") == 1 and "csel " not in follow, flags
        # The selected, zero-extended index is ready for the scaled add.
        assert re.search(r"ldrh w(\d+), [^\n]+[\s\S]*add x\d+, x\d+, x\1, lsl #3", follow), flags
        assert re.search(r"ldrh w(\d+), [^\n]+\n\s+cbz w\1,", asm("slot")), flags
        assert "csel x" in asm("insert") and "csel w" not in asm("insert"), flags
        model = Path(__file__).with_suffix(".xm")
        wide, _ = compile_case(*flags, f"--model={model}", "-mtune=long-load")
        assert "csel w" in wide("follow"), flags
        for name in ("slot", "insert"):
            assert "csel x" in wide(name) and "csel w" in wide(name), (flags, name)
        assert "csel w" not in wide("patch") and "csel " not in wide("boundary"), flags
        assert asm("sift").count("csel ") == asm("choose").count("csel ") == 2, flags
        narrow, _ = compile_case(*flags, "-mtune=cortex-a53")
        assert "csel w" not in narrow("follow") and "csel w" not in narrow("insert"), flags


test_arch = sys.argv[2]
for level in ("-O2", "-O3"):
    if test_arch == "x86_64":
        for abi in ("x", "sysv_abi", "ms_abi"):
            check("x86", "-target", "x86_64-unknown-linux-gnu", "-mabi=" + abi, level)
    if test_arch == "mips":
        for arch in ("mips", "mipsel"):
            check("mips", "-target", arch + "-unknown-elf", "-march=vr4300", "-mabi=o32", level)
            for cpu in ("mips32r2", "mips4", "vr4300", "r3000"):
                asm, _ = compile_case("-target", arch + "-unknown-elf", "-march=" + cpu, "-mabi=o32", level)
                moves = [len(re.findall(r"# mov[nz] ", asm(name))) for name in ("follow", "insert", "sift")]
                assert moves == ([0, 1, 2] if cpu in ("mips32r2", "mips4") else [0, 0, 0]), (cpu, moves)
    if test_arch == "aarch64":
        check("aarch64", "-target", "aarch64-none-elf", level)


if test_arch == "x86_64":
    # A five-cycle value select ties a one-cycle address select and a
    # four-cycle dependent load. One more cycle for the load breaks the tie.
    with tempfile.TemporaryDirectory() as directory:
        for latency in (4, 5):
            model = Path(directory) / "load.xm"
            model.write_text(f'''cpu "walk" {{
    architecture = "x86-64";
    inherits = "x86-64-v3";
    instruction "movl.2" {{ latency = 6; }}
    instruction "cmovnel" {{ latency = 5; }}
    instruction "movzwl.2" {{ latency = {latency}; }}
}}
''')
            asm, _ = compile_case("-target", "x86_64-unknown-linux-gnu", "-O2", f"--model={model}",
                                  "-mtune=walk", "-fif-conversion-limit=16")
            assert re.search("sbbq" if latency == 4 else r"cmov(?:a|b|ae|be)l", asm("follow")), latency
