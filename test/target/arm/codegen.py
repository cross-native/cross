# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check both ARM assemblers, large literal ranges and debug invariance."""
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


def check(target, cpu, path, level, extra=()):
    opts = ("-target", target + "-none-eabi")
    run(cc, *opts, "-O2", "-c", startup, "-o", work / "start.o")
    for debug in (False, True):
        stem = work / ("debug" if debug else "plain")
        run(cc, *opts, level, "-fcheck-machine-writes", *extra, *(["-g"] if debug else []),
            "-save-temps", "-c", path, "-o", stem.with_suffix(".o"))
        run(ld, work / "start.o", stem.with_suffix(".o"), "-o", stem)
        run(qemu, "-cpu", cpu, stem)
        if not debug and shutil.which("arm-none-eabi-as"):
            arch = {"arm": "armv4t", "armv7": "armv7-a"}.get(target, target)
            run("arm-none-eabi-as", "-march=" + arch, stem.with_suffix(".s"), "-o", work / "gnu.o")
    if shutil.which("llvm-objcopy"):
        for stem in ("debug", "plain"):
            run("llvm-objcopy", "--only-section=.text", "-O", "binary", work / (stem + ".o"), work / (stem + ".bin"))
        assert (work / "debug.bin").read_bytes() == (work / "plain.bin").read_bytes()


def inner_loops(body):
    """The text from each label to a conditional branch back to it, without loops that contain others."""
    rows = body.splitlines()
    at = {row[:-1]: n for n, row in enumerate(rows) if row.endswith(":")}
    ends = [(at.get(row.split()[-1], n), n) for n, row in enumerate(rows) if re.match(r"\tb[a-z]", row)]
    spans = [(a, b) for a, b in ends if a < b]
    return ["\n".join(rows[a:b + 1]) for a, b in spans
            if not any((c, d) != (a, b) and a <= c and d <= b for c, d in spans)]


# A discarded shift from a guarded conversion may see a constant count
# outside the immediate range, before simplification removes that path.
guarded_shift = work / "guarded_shift.x"
guarded_shift.write_text("""
global u32 guard(u32 x) {
    u32 n = 158;
    return n < 32 ? x >> n : 0;
}
""")
run(cc, "-target", "arm-none-eabi", "-O1", "-fno-tree-ccp", "-c", guarded_shift,
    "-o", work / "guarded_shift.o")


for target, cpu in [("arm", "arm926"), ("armv5te", "arm926"), ("armv6k", "arm11mpcore"), ("armv7", "cortex-a9")]:
    for level in ("-O0", "-Og", "-O1", "-O2", "-O3", "-Os", "-Oz"):
        check(target, cpu, source / "integer.x", level)
        if level in ("-O2", "-Os"):
            body = (work / "plain.s").read_text().split("\ndivision:\n")[1].split(".size")[0]
            assert ("\tclz " in body) == (level == "-O2" and target != "arm")
        if level == "-O2":
            assert "ldrcc r15,[r15," in (work / "plain.s").read_text()
            # Trial assemblies use ARM directive syntax too.
            check(target, cpu, source / "integer.x", level,
                  ("-finline-group-growth=64", "-finline-group-seed=0"))
        if level in ("-O2", "-Os"):
            records = source.parents[1] / "backend/native/word_copies.x"
            check(target, cpu, records, level)
            pick = (work / "plain.s").read_text().split("\npick:\n")[1].split(".size")[0]
            # The result now goes straight to the caller. A private call
            # can promise to preserve all but one scratch register.
            assert "r13" not in pick
            check(target, cpu, records, level, ("-fno-ipa-ra",))
            pick = (work / "plain.s").read_text().split("\npick:\n")[1].split(".size")[0]
            assert "ldmia " in pick and "stmia " in pick and "r13" not in pick
            check(target, cpu, records, level, ("-fno-machine-combine",))
            check(target, cpu, source.parents[1] / "backend/native/join_words.x", level)
            assert "orr " not in (work / "plain.s").read_text().split("combine:")[0]
            check(target, cpu, source / "dispatch.x", level)
            dispatch = (work / "plain.s").read_text().split("\ndispatch:")[1].split(".size")[0]
            assert ".jump.table." in dispatch and dispatch.count("[r13") <= 2
            if level == "-O2":
                assert "ldr r15,[r15," in dispatch
            if level == "-Os":
                check(target, cpu, source / "spills.x", level)
                body = (work / "plain.s").read_text().split("\npressure:")[1].split(".size")[0]
                assert "add r12,r13," not in body
            check(target, cpu, source / "operands.x", level)
            text = (work / "plain.s").read_text()

            def body_of(name):
                return text.split("\n" + name + ":")[1].split(".size")[0]

            for name, op, shift in (("scaled", "add", "lsl #3"), ("reverse", "rsb", "lsr #4"),
                                    ("shifted", "orr", "lsl r"), ("invert", "mvn", "lsl #5"),
                                    ("clear", "bic", "lsr #11"), ("rotate_xor", "eor", "ror #7")):
                assert any("\t" + op + " " in row and "," + shift in row for row in body_of(name).splitlines()), name
            for name, load, extend in (("half_load", "ldrsh", "sxth"), ("byte_load", "ldrsb", "sxtb")):
                assert "\t" + load + " " in body_of(name) and extend not in body_of(name)
            assert "\tcmn " in body_of("negative")
            for name, op, bound in (("above", "cmp", 2048), ("below", "cmn", 2048), ("within", "cmp", 65536)):
                assert re.search(rf"\t{op} r[0-9]+,#{bound}\n", body_of(name)), body_of(name)
            # A single-use XOR compared with zero is already a comparison
            # in MIR. Without that fold, select TEQ directly on the inputs.
            assert "\tcmp " in body_of("different") and "\teor " not in body_of("different")
            check(target, cpu, source / "operands.x", level, ("-fno-tree-ccp",))
            unfolded = (work / "plain.s").read_text().split("\ndifferent:")[1].split(".size")[0]
            assert "\tteq " in unfolded and "\teor " not in unfolded
            if level == "-O2" and target == "armv7":
                assert "adc " in body_of("carry") and "mov " not in body_of("carry")
                assert "uxth " not in body_of("low_parts")
            # Both selects and the returned bit can use one comparison.
            ranked = body_of("ranked")
            assert ranked.count("\tcmp ") == 1 and "\ttst " not in ranked
            assert "\tand " not in ranked and "\tuxtb " not in ranked
            assert "\tmov " in body_of("small") and "\tmvn " in body_of("minus")
            # At speed the loop's literal waits in a register.
            loop = inner_loops(body_of("repeated"))[-1]
            assert ("\tldr " in loop) == (level == "-Os") and "\tmovt " not in loop, loop
            for name, op in (("wide", "movt"), ("half", "movw"), ("extract", "ubfx"),
                             ("signed_field", "sbfx"), ("insert", "bfi")):
                assert ("\t" + op + " " in body_of(name)) == (target == "armv7"), (name, target)
            # A shift of an extended byte is a field, and its own extension.
            if target == "armv7":
                assert "\tsbfx " in body_of("extended_shift") and "\tsxtb " not in body_of("extended_shift")
                assert body_of("kept_shift").count("\tsxtb ") == 1 and "bfx " not in body_of("kept_shift")
            if target in ("armv6k", "armv7"):
                assert "uxtb " in body_of("byte") and ",ror #8" in body_of("byte")
                assert "uxtah " in body_of("add_half")
            else:
                assert "uxtah " not in text and "uxtb " not in text
            check(target, cpu, source / "predication.x", level)
            text = (work / "plain.s").read_text()
            assert "\tmovlt " in text and "\tmovgt " in text
            assert "\taddeq " in text and "\tstreq " in text and "\tcmpne " in text
            assert "\tbxeq " in text
            if target == "armv7" and level == "-O2":
                steps = body_of("steps")
                assert "sbcs " in steps and "bmi " not in steps and "bpl " not in steps
                assert "\tstr " in body_of("stitch") and "strne " not in body_of("stitch")
            pair = text.split("pick:")[1].split(".size")[0]
            assert pair.count("\tcmp ") + pair.count("\ttst ") == 1
            assert "\tbeq " not in pair and "\tbne " not in pair
            check(target, cpu, source / "registers.x", level)
            text = (work / "plain.s").read_text()
            assert "r12" in body_of("mix") and " r14," in body_of("mix")
            check(target, cpu, source / "registers.x", level, ("-ffixed-r12",))
            text = (work / "plain.s").read_text()
            assert "r12" not in body_of("mix")
            check(target, cpu, source / "registers.x", level, tuple(f"-ffixed-r{r}" for r in range(4, 12)))
            check(target, cpu, source / "hint.x", level)
            text = (work / "plain.s").read_text()
            for name in ("on_nonzero", "below", "negative", "keep"):
                body = body_of(name)
                assert body.count("\tcmp ") == 1 and "\ttst " not in body and "\tands " not in body
            assert "\tmoveq " in body_of("keep")
            check(target, cpu, source / "hint.x", level, ("-fno-compare-branch-fusion",))
            text = (work / "plain.s").read_text()
            assert "\ttst " in body_of("on_nonzero")
            check(target, cpu, source / "division.x", level)
            text = (work / "plain.s").read_text()
            # At size the unsigned operations can share private routines.
            assert ("\tclz " in body_of("check_signed")) == (target != "arm")
            inverse = level == "-O2" and target != "arm"
            assert ("\tumull " in body_of("check_word")) == inverse
            assert ("\tumull " in body_of("divide_each")) == inverse
            if inverse:
                assert body_of("word_pair").count("\tclz ") == 2
                assert "\tclz " not in inner_loops(body_of("divide_each"))[-1]
            check(target, cpu, source / "division.x", level, ("-fno-wide-digit-division",))
            text = (work / "plain.s").read_text()
            for name in ("check_signed", "check_pair", "reduce_words"):
                assert "\tclz " not in body_of(name)
            assert "\tumull " not in body_of("divide_each")
            check(target, cpu, source / "products.x", level)
            text = (work / "plain.s").read_text()
            assert "\tumull " in text and "\tsmull " in text
            assert "\tsmlal " in body_of("dot") and "\tumlal " in body_of("accumulate")
            assert ("\tumaal " in body_of("dual")) == (target in ("armv6k", "armv7"))
            for name in ("table_index", "divide_scale"):
                assert "bne " not in body_of(name) and body_of(name).count("\n\t") < 30
            assert "subcs " not in text.split("large:")[0]
            for name, op in (("full_product", "umull"), ("signed_product", "smull"), ("scaled", "mla")):
                body = text.split(name + ":")[1].split(".size")[0]
                assert "\t" + op + " " in body and "\tmul " not in body
            check(target, cpu, source / "products.x", level, ("-fno-div-by-constant",))
            assert "subcs " in (work / "plain.s").read_text()
            check(target, cpu, source / "streams.x", level, ("-fno-unroll-loops",))
            text = (work / "plain.s").read_text()
            assert "\tldmib " in body_of("adjacent") and body_of("adjacent").count("\tldr ") == 1
            assert "],#4" in text and ",#4]!" in text and ",#-4]!" in text
            if level in ("-Os", "-O2"):
                fills = body_of("fill_pairs") + body_of("reversed_pairs")
                assert fills.count("stmia ") == 1 and fills.count("!,{") == 1
                assert "ldmia " in body_of("pairs") or "],#8" in body_of("pairs")
            if level == "-O2":
                assert body_of("halves").count("],#2") == 2
                # No integer index survives the two byte walks. The third
                # stream in decode is indexed relative to the initial i.
                for name, count in (("distance", 2), ("decode", 3)):
                    loop = inner_loops(body_of(name))[-1]
                    assert loop.count("],#1") == count and not re.search(r"\[r\d+,r", loop)
                assert "],#" not in body_of("reuse") and "]!" not in body_of("reuse")
                # Its three factors stay in registers, and a loaded byte needs no mask.
                loop = inner_loops(body_of("shades"))[-1]
                assert "],#1" in loop and "],#3" in loop and "\tmov " not in loop and "\tand " not in loop, loop
            check(target, cpu, source / "decoder_loops.x", level, ("-fno-unroll-loops",))
            if level == "-O2":
                text = (work / "plain.s").read_text()
                loops = [loop for loop in inner_loops(body_of("convert")) if "\tstrb " in loop]
                assert len(loops) == 12 and not any("[r13" in loop for loop in loops), loops
            check(target, cpu, source / "countdown.x", level, ("-fno-unroll-loops",))
            text = (work / "plain.s").read_text()
            if level == "-O2":
                up = text.split("up:")[1].split(".size")[0]
                assert "\tsubs " in inner_loops(up)[-1] and "\tcmp " not in inner_loops(up)[-1], up
                for name, op in (("reverse", "subs"), ("ones", "ands")):
                    body = body_of(name)
                    loop = inner_loops(body)[-1]
                    assert "\t" + op + " " in loop and "\tcmp " not in loop and "\ttst " not in loop, loop
                    assert "\tb " not in body, body
            mask = text.split("mask:")[1].split(".size")[0]
            assert "\tands " in mask and "\ttst " not in mask
            check(target, cpu, source / "bursts.x", level, ("-fno-unroll-loops",))
            text = (work / "plain.s").read_text()
            assert "stmib r3,{r0,r1,r2}" in body_of("put")
            assert "ldmib r3,{r0,r1,r2}" in body_of("get")
            assert ("\tldrd " in body_of("words")) == (target == "armv7")
            assert ("\tstrd " in body_of("write")) == (target == "armv7")
            assert ("r15}" in body_of("visit")) == (target != "arm")
            assert ("bx r14" in body_of("visit")) == (target == "arm")
            assert "],#8" in body_of("stride")
            if level == "-O2" and target == "armv7":
                # The byte loads already define the words consumed by both phis.
                assert "\tmov " not in inner_loops(body_of("predict"))[-1]
                check(target, cpu, source / "bursts.x", level, ("-ffixed-r4", "-ffixed-r5"))
                text = (work / "plain.s").read_text()
                assert body_of("predict").count("],#1") == 5
            check(target, cpu, source / "transfers.x", level)
            text = (work / "plain.s").read_text()
            assert "\tldmia " in body_of("load")
            assert "\tstmia " in body_of("store")
            assert ("\tldrd " in text.split("last:")[1].split(".size")[0]) == (target != "arm")
            assert text.split("twice:")[1].split(".size")[0].count("\tldr ") == 2
        fp = source.parents[1] / "middle/floating_pressure.x"
        if target in ("armv6k", "armv7"):
            check(target, cpu, fp, level)
            check(target, cpu, fp, level, ("-mabi=aapcs_vfp",))
            if level == "-O2":
                check(target, cpu, source / "vfp_constants.x", level)
                assert "vldr d" in (work / "plain.s").read_text()
                check(target, cpu, source / "vfp_products.x", level, ("-mabi=aapcs_vfp", "-ffp-contract=off"))
                text = (work / "plain.s").read_text()
                assert "diffuse" not in text
                if target == "armv7":
                    names = re.findall(r"\bvmov (s\d+),r", body_of("colors"))
                    assert len(set(names)) >= 2
                assert "vmla.f32" in text and "vmls.f64" in text and "vnmls.f32" in text
                assert "vmov" not in text.split("\nround_trip:\n")[1].split(".size")[0]
                check(target, cpu, source / "vfp_products.x", level, ("-ffp-exception-behavior=strict",))
                assert "vmla." not in (work / "plain.s").read_text()
            check(target, cpu, source / "machine.x", level)
        else:
            check(target, cpu, fp, level)
            assert "vldr" not in (work / "plain.s").read_text()

# Four floating fields compete with a 2 KiB buffer for the low part
# of the frame. Each directly addressed field saves an address build.
for flags in ((), ("-fno-peephole2",)):
    check("armv6k", "arm11mpcore", source / "vfp_homes.x", "-Os", ("-mabi=aapcs", *flags))
    body = (work / "plain.s").read_text().split("\nprobe:\n")[1].split(".size")[0]
    assert any("vldr " in line and "[r12" in line for line in body.splitlines()) == bool(flags)

# The unread f64 result of a private call covers both halves of d0.
for level in ("-O1", "-O2", "-O3", "-Os"):
    for state in ((), ("-mthumb",)):
        check("armv7", "cortex-a9", source / "vfp_results.x", level, ("-mabi=aapcs_vfp", *state))

# Unsigned range check followed by a signed test. Include a narrow
# result, a different lower endpoint and a signed upper bound alone.
for mode in ("-marm", "-mthumb"):
    check("armv7", "cortex-a9", source / "saturate.x", "-O2", (mode,))
    text = (work / "plain.s").read_text()
    assert text.count("\tusat ") == 2 and re.search(r"usat .*#7,.*asr #3", text)
    check("armv7", "cortex-a9", source / "saturate.x", "-O2", (mode, "-fno-machine-combine"))
    assert "\tusat " not in (work / "plain.s").read_text()
check("arm", "arm926", source / "saturate.x", "-O2")
assert "\tusat " not in (work / "plain.s").read_text()

# The Boolean in ranked feeds both arms of an IT and one more
# addition. Keeping it low pays even if a low save is needed.
check("armv7", "cortex-a9", source / "operands.x", "-Os", ("-mthumb",))
ranked = (work / "plain.s").read_text().split("\nranked:")[1].split(".size")[0]
assert re.search(r"\tmovcc r[0-7],#1", ranked)

check("armv7", "cortex-a9", source / "operands.x", "-O2", ("-fno-machine-combine",))
text = (work / "plain.s").read_text()
assert "\tlsl " in text.split("scaled:")[1].split(".size")[0]
assert "\tbfi " not in text and "\tmovt " not in text
assert "#2048" not in text.split("\nabove:")[1].split(".size")[0]

for flag, guarded in (("-fno-if-conversion", False), ("-fif-conversion-limit=1", False),
                      ("-mtune=arm7tdmi", False), ("-mtune=cortex-a9", True)):
    check("armv7", "cortex-a9", source / "predication.x", "-O2", (flag,))
    text = (work / "plain.s").read_text()
    fill = text.split("fill:")[1].split(".size")[0]
    assert ("\tstrne " in fill) == guarded, flag
    if flag == "-fno-if-conversion":
        assert "\taddeq " not in text and "\tcmpne " not in text

check("armv7", "cortex-a9", source / "streams.x", "-O2", ("-fno-peephole2", "-fno-unroll-loops"))
assert "],#4" not in (work / "plain.s").read_text()

check("armv7", "cortex-a9", source / "countdown.x", "-O2", ("-fno-compare-branch-fusion",))
assert "\tands " not in (work / "plain.s").read_text()

for extra in ((), ("-mthumb",), ("-fno-if-conversion",)):
    check("armv7", "cortex-a9", source / "carry_reuse.x", "-O2", extra)
    text = (work / "plain.s").read_text()
    for name in ("add_over", "sub_under", "add_five", "sub_five", "add_clamp", "branch_over"):
        body = body_of(name)
        op = "subs" if name.startswith("sub") else "adds"
        assert "\t" + op + " " in body and "\tcmp " not in body, body
    assert "\tmovcs r0,#1" in body_of("add_over") and "\tmovcc r0,#1" in body_of("sub_under")
    assert "\tcmp " in body_of("higher_sum") and "\tcmp " in body_of("signed_less")
    if extra == ("-mthumb",):
        assert "\tcmp " in body_of("add_wide")
    if extra == ("-fno-if-conversion",):
        assert re.search(r"\tb(cs|cc) ", body_of("branch_over"))
    else:
        assert "\tstrcs " in body_of("branch_over")

check("armv7", "cortex-a9", source / "carry_reuse.x", "-O2", ("-fno-machine-combine",))
text = (work / "plain.s").read_text()
assert "\tcmp " in body_of("add_over") and "\tcmp " in body_of("sub_under")

# The generic ARMv4T tune also allows an adjacent pair.
check("arm", "arm926", source / "transfers.x", "-O2", ("-mtune=armv4t",))
assert "\tldmia " in (work / "plain.s").read_text().split("load:")[1].split(".size")[0]
check("armv7", "cortex-a9", source / "transfers.x", "-O2", ("-fno-peephole2",))
assert "\tldrd " not in (work / "plain.s").read_text()

check("armv7", "cortex-a9", source / "cursors.x", "-O2",
      tuple(f"-ffixed-r{r}" for r in range(7, 12)))
cycle = (work / "plain.s").read_text().split("cycle:")[1].split(".size")[0]
assert "str " in cycle and "bic " not in cycle

old = subprocess.run([cc, "-target", "armv5te-none-eabi", "-S", source.parents[1] / "middle/loaded_loop_bounds.x",
                      "-o", work / "old.s"], capture_output=True, text=True)
assert old.returncode and "atomic" in old.stderr, old.stderr

trap = work / "trap.x"
trap.write_text("global void stop() { $::trap(); }\n")
for level in ("-O0", "-O2"):
    run(cc, "-target", "arm-none-eabi", level, "-fcheck-machine-writes", "-S", trap, "-o", work / "trap.s")
    assert (work / "trap.s").read_text().count("0xe7f000f0") == 1

if shutil.which("arm-none-eabi-readelf"):
    obj = work / "frame.o"
    run(cc, "-target", "armv7-none-eabi", "-g", "-fasynchronous-unwind-tables", "-O2",
        "-fcheck-machine-writes", "-c", source / "integer.x", "-o", obj)
    frames = subprocess.check_output(["arm-none-eabi-readelf", "--debug-dump=frames", obj], text=True)
    assert ".debug_frame" in frames and ".eh_frame" in frames
    assert "Return address column: 14" in frames and "DW_CFA_def_cfa: r13" in frames

# A single straight-line block, no natural gap within reach of its first load.
rng = random.Random(15)
numbers = [rng.getrandbits(32) for _ in range(1300)]
long = work / "islands.x"
long.write_text("global volatile u32 sum; global i32 test_main() {\n" +
                "".join(f"sum += {k}u32;\n" for k in numbers) +
                f"return sum != {sum(numbers) % (1 << 32)}u32; }}\n")
check("arm", "arm926", long, "-O2")


# Hardware division is optional on v7-A. Use an implementation with
# both states and check the quotient in either order of evaluation.
for state in ("-marm", "-mthumb"):
    for level in ("-O0", "-O2", "-Os"):
        check("armv7", "cortex-a15", source / "idiv.x", level, (state, "-midiv"))
        text = (work / "plain.s").read_text()
        for name, op in (("quotient_first", "udiv"), ("remainder_first", "sdiv")):
            body = text.split(name + ":\n", 1)[1].split(".size", 1)[0]
            assert body.count("\t" + op + " ") == 1 and "\tmls " in body, (state, level, name)
        body = text.split("constant_divisor:\n", 1)[1].split(".size", 1)[0]
        if level == "-Os":
            assert "\tudiv " in body
        if level == "-O2":
            assert "\tudiv " not in body
    check("armv7", "cortex-a15", source / "division.x", "-O2", (state, "-march=cortex-a15"))
    check("armv7", "cortex-a9", source / "idiv.x", "-Os", (state, "-march=cortex-a7", "-mno-idiv"))
    assert "div " not in (work / "plain.s").read_text()

# The upper word of the masked selector is zero. No test compares it.
for triple, cpu, state in (("arm", "arm926", ()), ("armv7", "cortex-a9", ("-marm",)), ("armv7", "cortex-a9", ("-mthumb",))):
    check(triple, cpu, source / "m_dispatch.x", "-O2", state)
    body = (work / "plain.s").read_text().split("dispatch:\n", 1)[1].split(".size", 1)[0]
    assert "cmpeq" not in body, (triple, state)

# Give each computed branch its own prediction history, the entry too. At size
# goals and with jump threading disabled the handlers still share a jump.
for state in ("-marm", "-mthumb"):
    for level, opts, sites in (("-O2", (), 5), ("-O2", ("-fno-thread-jumps",), 2), ("-Os", (), 2)):
        check("armv7", "cortex-a9", source / "dispatch_sites.x", level, (state, *opts))
        body = (work / "plain.s").read_text().split("run_stream:")[1].split(".size")[0]
        assert len(re.findall(r"\bbx r[0-9]+", body)) == sites, (state, opts, sites)

# VFP11 can start the second transfer before converting the first.
check("armv6k", "arm11mpcore", source / "schedule.x", "-O2", ("-march=arm1176jzf-s", "-mabi=aapcs_vfp"))
channel = (work / "plain.s").read_text().split("\nchannel:")[1].split(".size")[0]
assert re.search(r"\tvmov s\d+,r\d+\n\tvmov s\d+,r\d+", channel), channel

# Two independent chains, first with virtual names, then with destructive
# accumulators. Check the two scheduling switches independently.
for mode in ("-marm", "-mthumb"):
    opts = (mode, "-mabi=aapcs_vfp")
    def scheduled(*flags):
        check("armv7", "cortex-a9", source / "schedule.x", "-O2", (*opts, *flags))
        return (work / "plain.s").read_text()

    def operations(assembly, function):
        body = assembly.split("\n" + function + ":")[1].split(".size")[0]
        return re.findall(r"\t(v(?:add|sub|mul|mla)\.f32) ", body)

    pre = scheduled("-fno-schedule-insns2")
    post = scheduled("-fno-schedule-insns")
    # The temporary for the first load is overwritten by the second.
    # Reusing the add's destination lets both loads start first.
    def spaced(assembly):
        body = assembly.split("\nspaced:")[1].split(".size")[0]
        return re.findall(r"\t(ldr|adds?) ", body)[:2]

    assert spaced(post) == ["ldr", "ldr"]
    assert spaced(scheduled("-fno-schedule-insns", "-fno-rename-registers"))[1].startswith("add")
    # Independent byte streams have different destinations before
    # allocation. Later name reuse can introduce a false dependency.
    for name in ("streams", "direct"):
        streams = pre.split("\n" + name + ":")[1].split(".size")[0]
        assert re.search(r"\tldrb [^\n]+\n\tldrb ", streams), streams
    assert operations(pre, "sums")[:2] == ["vadd.f32", "vadd.f32"]
    assert operations(post, "chains")[:2] == ["vmla.f32", "vmla.f32"]
    off = scheduled("-fno-schedule-insns", "-fno-schedule-insns2")
    assert operations(off, "sums")[1] == "vsub.f32"
    assert operations(off, "chains")[1] == "vmul.f32"
    assert scheduled("-mtune=armv7-a") == scheduled("-mtune=armv7-a", "-fno-schedule-insns", "-fno-schedule-insns2")
    for tuning in ("cortex-a53", "cortex-a57"):
        scheduled("-mtune=" + tuning)
        assert "vmla.f32" in scheduled("-march=" + tuning)
