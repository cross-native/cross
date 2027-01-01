# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise generated Thumb code with an A32 caller and both assemblers."""

from pathlib import Path
import random
import re
import shutil
import subprocess
import sys

cc, assembler, ld, directory = sys.argv[1:]
startup = Path(__file__).resolve().parents[2] / "backend/native/linux_start.x"
work = Path(directory)
work.mkdir(exist_ok=True, parents=True)
source = Path(__file__).parent
qemu = shutil.which("qemu-arm") or shutil.which("qemu-arm-static")
if not qemu:
    sys.exit(77)


def run(*args):
    subprocess.run(args, check=True, timeout=120)


target = ("-target", "armv7-none-eabi")
start = work / "start.o"
run(cc, *target, "-O2", "-c", startup, "-o", start)


def execute(obj):
    run(ld, start, obj, "-o", work / "app")
    run(qemu, "-cpu", "cortex-a9", work / "app")


def check(path, level, *options):
    obj = work / "test.o"
    run(cc, *target, "-mthumb", level, "-fcheck-machine-writes", *options,
        "-save-temps", "-c", path, "-o", obj)
    text = obj.with_suffix(".s").read_text()
    assert text.startswith(".syntax unified\n.thumb\n")
    execute(obj)
    if shutil.which("arm-none-eabi-as") and "-g" not in options:
        run("arm-none-eabi-as", "-march=armv7-a", obj.with_suffix(".s"), "-o", work / "gnu.o")
        execute(work / "gnu.o")
    return text


def assembly(*flags):
    return subprocess.check_output([cc, *target, *flags, "-O2", "-S", source / "integer.x", "-o", "-"])


# Plain assembly starts in the selected state too. This source has
# no directive that would override the command line.
plain = work / "plain.s"
plain.write_text(".syntax unified\n.text\n.global test_main\n.type test_main,%function\n"
                 "test_main:\n  movs.n r0,#0\n  bx r14\n")
run(assembler, *target, "-mthumb", plain, "-o", work / "plain.o")
execute(work / "plain.o")
assert assembly() == assembly("-mthumb", "-marm")
assert assembly("-mthumb") == assembly("-marm", "-mthumb")
result = subprocess.run([cc, *target, "-march=armv6t2", "-mthumb", "-S", source / "integer.x",
                         "-o", work / "invalid.s"], text=True, capture_output=True)
assert result.returncode and "requires ARMv7-A" in result.stderr

records = source.parents[1] / "backend/native/word_copies.x"
for level in ("-O2", "-Os"):
    check(records, level)
    check(records, level, "-g", *(f"-ffixed-r{r}" for r in range(4, 12)))

for level in ("-O0", "-Og", "-O1", "-O2", "-O3", "-Os", "-Oz"):
    check(source / "integer.x", level)
    check(source / "machine.x", level)
    check(source / "thumb.x", level, "-ffunction-sections")
    if level in ("-O2", "-Os"):
        for name in ("bursts", "countdown", "cursors", "dispatch", "division", "hint", "operands",
                     "predication", "products", "registers", "streams", "transfers"):
            check(source / (name + ".x"), level)
        check(source / "registers.x", level, *(f"-ffixed-r{r}" for r in range(4, 12)))
        check(source / "products.x", level, "-fno-div-by-constant")
        check(source / "machine.x", level, "-mabi=aapcs_vfp", "-g")

text = check(source / "streams.x", "-Os", "-fno-unroll-loops")
fills = "".join(text.split("\n" + name + ":")[1].split(".size")[0] for name in ("fill_pairs", "reversed_pairs"))
assert fills.count("stmia ") == 1 and fills.count("!,{") == 1
text = check(source / "streams.x", "-O2", "-fno-unroll-loops")
for name, count in (("distance", 2), ("decode", 3)):
    body = text.split("\n" + name + ":")[1].split(".size")[0]
    assert body.count("],#1") == count and not re.search(r"\[r\d+,r", body)

assert "vldr d" in check(source / "vfp_constants.x", "-O2")
text = check(source / "thumb.x", "-O2")
for name in ("three", "seven"):
    body = text.split("\n" + name + ":")[1].split(".size")[0]
    assert ",lsl #" in body and "\tmul" not in body and "\tmla " not in body, body
products = check(source / "vfp_products.x", "-O2", "-mabi=aapcs_vfp", "-ffp-contract=off")
assert "vmla.f32" in products and "vmls.f64" in products and "vnmls.f32" in products
assert "vmov" not in products.split("\nround_trip:\n")[1].split(".size")[0]
assert "vmla." not in check(source / "vfp_products.x", "-O2", "-fno-machine-combine")

# Borrow across a signed comparison, shift into N, and share a
# modified immediate between far fields. T32 STRD can name r1, r0.
small = source / "thumb_size.x"
text = check(small, "-Os", "-fno-eval-calls")
assert text.count("\tsbcs ") >= 4
assert "\tlsls " in text.split("\nbit:")[1].split(".size")[0]
fields = text.split("\nfields:")[1].split(".size")[0]
assert "\tmovw " not in fields and fields.count("\tadd ") == 1
assert "vmov.f32 " in text and "strd r1,r0," in text
assert "vmla.f32 " in text and "vmls.f32 " in text
check(small, "-Os", "-g", "-fasynchronous-unwind-tables")
check(small, "-Os", "-fno-eval-calls", *(f"-ffixed-r{r}" for r in range(4, 12)))

# Multiple pools inside a block of mixed 16- and 32-bit instructions.
rng = random.Random(320000)
numbers = [rng.getrandbits(32) for _ in range(1300)]
islands = work / "islands.x"
islands.write_text("global volatile u32 sum; global i32 test_main() {\n" +
                   "".join(f"sum += {k}u32;\n" for k in numbers) +
                   f"return sum != {sum(numbers) % (1 << 32)}u32; }}\n")
check(islands, "-O2", "-fno-machine-combine")
check(source / "thumb.x", "-O2", "-g", "-fasynchronous-unwind-tables", "-ffunction-sections")
if readelf := shutil.which("arm-none-eabi-readelf"):
    obj = work / "test.o"
    symbols = subprocess.check_output([readelf, "-Ws", obj], text=True)
    funcs = re.findall(r"\s+\d+:\s+(\w+)\s+\d+ FUNC\s+GLOBAL", symbols)
    assert len(funcs) >= 6 and all(int(addr, 16) & 1 for addr in funcs)
    frames = subprocess.check_output([readelf, "--debug-dump=frames", obj], text=True)
    assert ".debug_frame" in frames and ".eh_frame" in frames
    assert "Code alignment factor: 2" in frames and "Return address column: 14" in frames
    lines = subprocess.check_output([readelf, "--debug-dump=rawline", obj], text=True)
    assert re.search(r"Minimum Instruction Length:\s+2", lines)

# The range check remains ahead of both widths. Beyond byte reach,
# each entry is a halfword even for the first few destinations.
text = check(source / "integer.x", "-O2")
assert "\ttbb " in text
text = check(source / "predication.x", "-O2")
assert "\tite " in text and "\titttt " in text
steps = text.split("\nsteps:")[1].split(".size")[0]
assert re.search(r"\tsbcs [^\n]*\n(?:[.\w]+:\n)*\t(?:b|it[te]* )(?:mi|pl)\b", steps), steps
text = check(source / "predication.x", "-O2", "-fno-if-conversion")
assert "\tcbz " in text and "\tcbnz " in text
text = check(source / "predication.x", "-O2", "-fno-compare-branch-fusion")
assert "\tcbz " not in text and "\tcbnz " not in text

switch = work / "many.x"
switch.write_text(
    "global volatile u32 seed = 30;\n"
    "[[noinline]] global u32 many(u32 k) { switch (k) {\n"
    + "".join(f"case {n}: return seed + {n + 7};\n" for n in range(90))
    + "default: return 99; } }\n"
    "global i32 test_main() { for (u32 k = 0; k < 90; ++k)\n"
    "    if (many(k) != k + 37) return 1; return many(99) != 99; }\n"
)
assert "\ttbh " in check(switch, "-Os")
check(switch, "-O2", "-ffunction-sections", "-g")

# Five halfwords including the return. The low-half add in carry
# supplies C to the high half before the logical operation.
for level in ("-O2", "-Os", "-Oz"):
    text = check(source / "thumb_narrow.x", level)
    body = text.split("\ncompact:")[1].split(".size")[0]
    assert all("\t" + op + " " in body for op in ("adds", "eors", "muls", "lsrs"))
    if readelf:
        symbols = subprocess.check_output([readelf, "-Ws", work / "test.o"], text=True)
        assert re.search(r"\s10 FUNC\s+GLOBAL.* compact$", symbols, re.MULTILINE)
    check(source / "thumb_narrow.x", level, "-g", "-ffixed-r2", "-ffixed-r3", "-ffixed-r4")
