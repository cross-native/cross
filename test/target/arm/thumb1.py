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
sys.path.insert(0, str(source.parents[1] / "backend/native"))
from debug_invariance import code_lines

qemu = shutil.which("qemu-arm") or shutil.which("qemu-arm-static")
if not qemu:
    sys.exit(77)


def run(*args):
    subprocess.run(args, check=True, timeout=120)


def check(path, level, *options):
    obj = work / "target.o"
    run(cc, *target, "-mthumb", level, "-fcheck-machine-writes", *options,
        "-save-temps", "-c", path, "-o", obj)
    asm = obj.with_suffix(".s")
    text = asm.read_text()
    assert text.startswith(".syntax unified\n.thumb\n")
    thumb = re.sub(r"\.arm\n.*?\.thumb\n", "", text, flags=re.S)
    assert not re.search(r"^\s*(it[te]*|[su]mull|clz|[su]div|blx?\.w|v\w+\.f\d+)\s", thumb, re.M)
    objects = [obj]
    if shutil.which("arm-none-eabi-as") and "-g" not in options:
        objects.append(work / "gnu.o")
        run("arm-none-eabi-as", "-march=" + arch, asm, "-o", objects[-1])
    for item in objects:
        run(ld, work / "start.o", item, "-o", work / "app")
        run(qemu, "-cpu", cpu, work / "app")
    return text


def reject(path, reason, *extra):
    result = subprocess.run([cc, *target, "-mthumb", *extra, "-S", path, "-o", work / "bad.s"],
                            capture_output=True, text=True)
    assert result.returncode and reason in result.stderr, result.stderr[:180]


def streams():
    path = source / "thumb_streams.x"
    plain = check(path, "-O2")
    body = lambda name: plain.split(name + ":")[1].split(".size")[0]
    assert "stmia " in body("fill") and "!,{" in body("fill")
    assert body("clamp").rfind("cmp ") < body("clamp").index("strh ")
    assert "bmi " in body("extract")
    assert body("advance").count("mov") <= 1
    assert "ands " not in body("filter") and "uxtb " not in body("filter")
    if arch in ("armv6k", "armv6-m"):
        assert "uxth " in body("extract") and "uxtb " in body("extract")
    assert code_lines(plain.encode()) == code_lines(check(path, "-O2", "-g").encode())
    check(path, "-O2", "-ffixed-r4", "-ffixed-r5", "-ffixed-r8", "-ffixed-r9")


def indexed():
    path = source / "thumb_indexed.x"
    plain = check(path, "-O2")
    biased = plain.split("biased:")[1].split(".size")[0]
    masked = plain.split("masked:")[1].split(".size")[0]
    assert biased.count("\tldr ") == 1 and "words-514" in biased, biased
    assert "ands " not in masked and "\tldr " not in masked, masked
    body = plain.split("lookup:")[1].split(".size")[0]
    assert "ldrsh " in body and "ldrsb " in body
    assert re.search(r"str r[0-7], *\[r[0-7], *r[0-7]\]", body)
    assert code_lines(plain.encode()) == code_lines(check(path, "-O2", "-g").encode())
    check(path, "-O2", "-ffixed-r4", "-ffixed-r5", "-ffixed-r8")


def saves():
    path = source / "thumb_frames.x"
    for level in ("-O0", "-O1", "-O2", "-Os", "-Oz"):
        text = check(path, level)
        if level in ("-O0", "-O1"):
            continue
        assert code_lines(text.encode()) == code_lines(check(path, level, "-g").encode())
        body = lambda name: text.split(name + ":")[1].split(".size")[0]
        # The link stands in the list of the low registers, and high
        # registers share one list.
        assert re.search(r"push {r[4-7,r]*,r14}", body("beside")), body("beside")
        if arch == "armv4t":
            assert re.search(r"pop {r3}\n\s*bx r3\n", body("beside")), body("beside")
            assert "bx r14" in body("quad"), body("quad")
        else:
            assert re.search(r"pop {r[4-7,r]*,r15}", body("beside")), body("beside")
        if level == "-O2":
            assert re.search(r"mov r5,r(?:9|10|11)\n(?:\s*mov .*\n)*\s*push {r4,r5", body("pressed")), body("pressed")
            assert re.search(r"ldmia r[0-7]!,{r[0-7]}", body("total")), body("total")
            assert re.search(r"stmia r[0-7]!,{r[0-7]}\n\s*subs .*\n\s*bne ", body("fill")), body("fill")
    check(path, "-O2", "-fasynchronous-unwind-tables", "-fno-peephole2")
    check(path, "-Os", "-ffixed-r3")


rng = random.Random(340000)
numbers = [rng.getrandbits(32) for _ in range(520)]
large = work / "far.x"
large.write_text("global volatile u32 sum; [[noinline]] global void far(u32 count) {\n"
                 "while (count != 0) {\n" +
                 "".join(f"sum += {n}u32;\n" for n in numbers) +
                 "count -= 1; } }\nglobal i32 test_main() { far(0); far(2);\n"
                 f"return sum != {2 * sum(numbers) % (1 << 32)}u32; }}\n")
for arch, cpu in (("armv4t", "arm926"), ("armv5te", "arm926"), ("armv6k", "arm11mpcore")):
    target = ("-target", arch + "-none-eabi")
    run(cc, *target, "-O2", "-c", startup, "-o", work / "start.o")
    for level in ("-O0", "-O2", "-Os"):
        for name in ("thumb1", "integer", "division", "products", "thumb_narrow"):
            check(source / (name + ".x"), level, "-ffunction-sections")
    check(source.parents[1] / "backend/native/word_copies.x", "-Os", "-g")
    check(source / "unreached_blocks.x", "-O2", "-fno-inline-functions", "-fno-tree-ccp", "-fno-thread-jumps",
          "-fno-tree-cfg-cleanup")
    indexed()
    streams()
    saves()
    hot = source / "hot_homes.x"
    limited = ("-ffixed-r4", "-ffixed-r5", "-ffixed-r8", "-ffixed-r10")
    check(hot, "-O2", *limited)
    check(hot, "-O2", "-fno-move-loop-invariants")
    check(hot, "-O2", "-fno-schedule-insns", "-fno-peephole2")
    small = check(hot, "-Os", *limited)
    assert code_lines(small.encode()) == code_lines(check(hot, "-Os", "-g", *limited).encode())
    assert "lsls " in small.split("bump:")[1].split(".size")[0]
    assert not re.search(r"\bmov r(?:8|9|10|11),r[0-7]", small)
    assert ("r15}" in small) == (arch != "armv4t")
    plain = check(hot, "-O2")
    assert code_lines(plain.encode()) == code_lines(check(hot, "-O2", "-g").encode())
    assert "lsls" in plain.split("bump:")[1].split(".size")[0]
    # The row selector is already in a register when the switch starts.
    rows = plain.split("rows:")[1].split(".size")[0]
    assert not re.search(r"ldr (r[0-7]),\[r13,.*\n\s*cmp \1,#(?:0|2)\b", rows)
    near = plain.split("neighbors:")[1].split(".size")[0]
    assert near.count("ldr ") == 1 and "adds " in near and "subs " in near
    loop = plain.split("scramble:")[1].split(".size")[0]
    assert re.search(r"\bmov r(?:8|9|10|11),r[0-7]", loop)
    if arch == "armv4t":
        run(cc, *target, "-marm", "-O2", "-fcheck-machine-writes", "-S", hot, "-o", work / "hot.s")
        assert "ldrsh" in (work / "hot.s").read_text().split("extend:")[1].split(".size")[0]
    wide = source / "long_products.x"
    products = check(wide, "-O2")
    assert "bx pc" in products and ".arm\n" in products and "mla " in products
    assert "add r12,pc,#1" in products and "bx r12" in products
    body = lambda name: products.split(name + ":")[1].split(".size")[0]
    assert body("chain").count("bx pc") == 1
    for name in ("triple", "decimal", "sparse", "top"):
        assert "mul" not in body(name)
    if objdump := shutil.which("arm-none-eabi-objdump"):
        disasm = subprocess.check_output([objdump, "-d", work / "target.o"], text=True)
        assert "umull" in disasm and "mla" in disasm
    assert ".arm\n" not in check(wide, "-O2", "-mno-a32")
    assert ".arm\n" not in check(wide, "-O2", "-ffixed-r12")
    check(wide, "-Os", "-ffixed-r4", "-ffixed-r5", "-ffixed-r8", "-ffixed-r10")
    check(wide, "-O2", "-fno-machine-combine")
    frame = ("-ffixed-r7", "-fasynchronous-unwind-tables", "-ffunction-sections")
    plain = check(source / "thumb1.x", "-O2", *frame)
    debug = check(source / "thumb1.x", "-O2", *frame, "-g")
    assert code_lines(plain.encode()) == code_lines(debug.encode())
    if dwarf := shutil.which("llvm-dwarfdump"):
        run(dwarf, "--verify", work / "target.o")
    if readelf := shutil.which("arm-none-eabi-readelf"):
        frames = subprocess.check_output([readelf, "--debug-dump=frames", work / "target.o"], text=True)
        assert "Code alignment factor: 2" in frames and "r14" in frames
    text = check(large, "-O2", "-fno-unroll-loops")
    assert text.count(".p2align 2") > 4
    assert ".branch." in text and "+1" in text
    table = check(source / "dispatch.x", "-O2")
    assert ".jump.table." in table and "+1" in table
    fixed = check(source / "thumb1.x", "-O2", "-ffixed-r12")
    assert not re.search(r"\br12\b", fixed)
    if arch == "armv5te":
        # Register BLX arrived with v5T, before the DSP extension.
        assert "\tblx " in check(source / "thumb1.x", "-O2", "-march=armv5t")
    if arch == "armv6k":
        reject(source / "registers.x", "free register among r4 to r7", *(f"-ffixed-r{r}" for r in range(4, 8)))
        reject(source / "thumb1.x", "require VFP", "-mabi=aapcs_vfp")
        reject(source / "thumb1.x", "Thumb-1 requires software floating point", "-mhard-float")
        atom = work / "atom.x"
        atom.write_text("[[atomic]] global u32 x; global u32 read() { return x; }\n")
        reject(atom, "atomic operations in Thumb-1")

# On ARMv6-M there is no other state in which to issue SMULL. Test
# extrema of the signed upper halves and carry from both cross products.
arch, cpu = "armv6-m", "cortex-m0"
target = ("-target", "thumbv6m-none-eabi")
run(cc, *target, "-O2", "-c", startup, "-o", work / "start.o")
indexed()
streams()
saves()

# The pair is one call even when the remainder appears first.
words = work / "words.x"
words.write_text("""
[[noinline]] global u32 pairs(u32 x, u32 y, u32 z) {
    return x / y + x % y + z % x + z / x;
}
[[noinline]] global i32 remainders(i32 x, i32 y, i32 z) {
    return x % y - z % x;
}
[[noinline]] global u32 quotients(u32 x, u32 y, u32 z) {
    return x / y + z / x;
}
global i32 test_main() {
    if (pairs(11, 4, 36) != 11 || pairs(0x80000000, 3, 0xffffffff) != 0xaaaaaaac) return 1;
    if (remainders(-11, 4, 36) != -6 || remainders(11, -4, -36) != 6) return 2;
    return quotients(11, 4, 36) != 5;
}
""")
plain = check(words, "-Os", "-fno-eval-calls")
for name in ("divmod_u32", "rem_i32", "div_u32"):
    assert plain.count("\n__cross_" + name + ":") == 1
assert code_lines(plain.encode()) == code_lines(check(words, "-Os", "-g", "-fno-eval-calls").encode())
assert "__cross_div_u32" not in check(words, "-Os", "-fno-share-operations")
assert "__cross_div_u32" not in check(words, "-O2")
check(words, "-Oz", "-fno-private-abi")

# Materialize zero tests and unsigned comparisons from carry.
comparisons = work / "comparisons.x"
comparisons.write_text("""
[[noinline]] global u32 zero(u32 a) { return a == 0; }
[[noinline]] global u32 different(u32 a, u32 b) { return a != b; }
[[noinline]] global u32 greater(u32 a, u32 b) { return a > b; }
[[noinline]] global u32 below(u64 a, u64 b) { return a <= b; }
global i32 test_main() {
    if (!zero(0) || zero(0x80000000) || zero(1)) return 1;
    if (!different(0xffffffff, 0) || different(7, 7)) return 2;
    if (!greater(0xffffffff, 1) || greater(2, 2)) return 3;
    if (!below(0xffffffff, 0x100000000) || below(0x100000000, 0xffffffff)) return 4;
    if (!below(0x8000000000000000, 0x8000000000000000)) return 5;
    return 0;
}
""")
plain = check(comparisons, "-Os", "-fno-eval-calls")
assert "adcs " in plain.split("\nzero:")[1].split(".size")[0]
assert plain.split("\nbelow:")[1].split(".size")[0].count("sbcs ") >= 2
assert code_lines(plain.encode()) == code_lines(check(comparisons, "-Os", "-fno-eval-calls", "-g").encode())
check(comparisons, "-Os", "-fno-machine-combine")

# Shortening the inner branches puts the outer one in conditional
# range. The local word in frame fits below the saved registers.
compact = work / "compact.x"
compact.write_text("""global volatile u32 sum;
[[noinline]] global u32 read_sum(u32 n) { sum += n; return sum; }
[[noinline]] global u32 frame(u32 x) {
    volatile u32 n = x;
    return read_sum(x) + n;
}
[[noinline]] global u32 sign(i32 x) { return x < 0; }
[[noinline]] global u32 nonneg(i32 x) { return x >= 0; }
[[noinline]] global u32 unary(i32 x) { return !x; }
[[noinline]] global void near(u32 z) {
    if (z) {
""" + "".join(f"        if (z & {1 << n}) sum += {n};\n" for n in range(1, 17)) + """    }
}
global i32 test_main() {
    near(0);
    near(0xffff);
    if (frame(3) != 126) return 1;
    if (!sign(-1) || sign(1) || !nonneg(0) || nonneg(-5)) return 2;
    if (!unary(0) || unary(-1)) return 3;
    return 0;
}
""")
fast = check(compact, "-O2", "-fno-eval-calls")
assert ".branch." not in fast.split("\nnear:")[1].split(".size")[0]
plain = check(compact, "-Os", "-fno-eval-calls")
body = lambda name: plain.split("\n" + name + ":")[1].split(".size")[0]
assert ".branch." not in body("near")
assert "push {r2,r3," in body("frame") and "pop {r2,r3," in body("frame")
assert "lsrs " in body("nonneg") and "adcs " in body("unary")
assert code_lines(plain.encode()) == code_lines(check(compact, "-Os", "-fno-eval-calls", "-g").encode())
check(compact, "-Os", "-ffixed-r3")
check(compact, "-Oz", "-fasynchronous-unwind-tables")

# A saved link permits a long backedge without a literal and a low
# scratch. The final direct call can return with the saved link in PC.
linked = work / "linked.x"
linked.write_text("""global volatile u32 sum;
[[noinline]] global u32 step(u32 n) { sum += n; return sum; }
[[noinline]] global u32 long_loop(u32 n) {
    while (n != 0) {
        step(n);
""" + "".join(f"        sum += {k}u32;\n" for k in range(1, 321)) + """
        n -= 1;
    }
    return step(7);
}
global i32 test_main() {
    if (long_loop(0) != 7) return 1;
    return long_loop(2) != 102737;
}
""")
plain = check(linked, "-Os")
body = plain.split("\nlong_loop:")[1].split(".size")[0]
assert re.search(r"\bbl [.]L.*[.]bb", body) and body.count("bl step") == 2 and "r15}" in body
assert code_lines(plain.encode()) == code_lines(check(linked, "-Os", "-g").encode())
check(linked, "-Os", "-ffixed-r7", "-fasynchronous-unwind-tables")

values = [-2147483648, -2147418113, -65537, -1, 0, 65535, 65536, 2147483647]
cases = "".join(f"if (product((i32){a}i64, (i32){b}i64) != {a*b}i64) return 1;\n"
                for a in values for b in values)
signed = work / "signed.x"
signed.write_text("[[noinline]] global i64 product(i32 a, i32 b) { return (i64)a * b; }\n"
                  "global i32 test_main() {\n" + cases + "return 0; }\n")
for level in ("-O0", "-O2", "-Os"):
    check(source / "products.x", level)
    text = check(signed, level)
    assert ".arm\n" not in text
    if level == "-O2":
        assert text.split("product:")[1].split(".size")[0].count("muls") == 5
    check(source / "m_dispatch.x", level)
    if level in ("-O2", "-Os"):
        floats = check(source / "m_float.x", level)
        if level == "-Os":
            assert "__cross_pack_f64:" in floats
            sub = floats.split("__cross_sub_f64:")[1].split(".size")[0]
            assert "__cross_add_f64" in sub
            assert code_lines(floats.encode()) == code_lines(check(source / "m_float.x", level, "-g").encode())

# The word trial may need a 33rd bit even when the quotient fits.
division = source / "division.x"
assert code_lines(check(division, "-O2").encode()) == code_lines(check(division, "-O2", "-g").encode())
check(division, "-O2", "-ffixed-r4", "-ffixed-r8", "-ffixed-r9")
check(division, "-O2", "-fno-wide-digit-division")

# Two products for the low word including carry, one for the high word,
# and none for a factor next to a power of two.
carry = check(source / "carry_reuse.x", "-O2")
for name in ("add_over", "sub_under", "add_five", "sub_five", "add_clamp", "branch_over"):
    body = carry.split("\n" + name + ":")[1].split(".size")[0]
    assert "\tcmp " not in body, body

products = check(source / "long_products.x", "-O2")
for name, count in {"thousand": 3, "triple": 0, "halfword": 0}.items():
    assert products.split(name + ":")[1].split(".size")[0].count("muls") == count
