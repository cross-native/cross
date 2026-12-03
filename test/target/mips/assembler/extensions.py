# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

assembler, compiler, output = sys.argv[1:]
out = Path(output)
out.mkdir(parents=True, exist_ok=True)


def run(*args, reject=None):
    result = subprocess.run(args, capture_output=True, text=True, timeout=30)
    if reject is None:
        assert result.returncode == 0, f"{args}\n{result.stderr}"
    else:
        assert result.returncode != 0 and re.search(reject, result.stderr), (
            f"{args}\n{result.stderr}"
        )
    return result.stdout


def text_words(obj, micro=False):
    data = obj.read_bytes()
    order = ">" if data[5] == 2 else "<"
    header = order + ("16xHHIIIIIHHHHHH" if data[4] == 1 else "16xHHIQQQIHHHHHH")
    _, _, _, _, _, start, _, _, _, _, stride, count, strings = struct.unpack_from(header, data)
    section_header = order + ("IIIIIIIIII" if data[4] == 1 else "IIQQQQIIQQ")
    sections = [
        struct.unpack_from(section_header, data, start + i * stride)
        for i in range(count)
    ]
    names = sections[strings][4]
    for name, _, _, _, offset, size, *_ in sections:
        if data[names + name:].startswith(b".text\0"):
            if micro:
                halfwords = struct.unpack_from(order + "H" * (size // 2), data, offset)
                return tuple((hi << 16) | lo for hi, lo in zip(halfwords[::2], halfwords[1::2]))
            return struct.unpack_from(order + "I" * (size // 4), data, offset)
    raise AssertionError(f"missing .text in {obj}")


# Fixed words are from the ISA diagrams. Where available, compare them with
# a second assembler under both byte orders.
cases = {
    ("octeon2", "n64", ()): (
        """baddu $2,$3,$4
bbit0 $3,4,1f
nop
1:
bbit132 $3,31,2f
nop
2:
cins $2,$3,7,4
exts32 $2,$3,7,4
seq $2,$3,$4
snei $2,$3,-512
dpop $2,$3
dmul $2,$3,$4
saa $3,($4)
saad $3,($4)
""",
        (0x70641028, 0xC8640001, 0, 0xF87F0001, 0, 0x706221F2, 0x706221FB,
         0x7064102A, 0x7062802F, 0x7060102D, 0x70641003, 0x70830018, 0x70830019),
    ),
    ("74kf", "o32", ("-mdspr2",)): (
        """absq_s.ph $2,$3
adduh.qb $2,$3,$4
dpaq_s.w.ph $ac1,$3,$4
extr.w $2,$ac1,5
lwx $2,$3($4)
insv $2,$3
""",
        (0x7C031252, 0x7C641018, 0x7C640930, 0x7CA20838, 0x7C83100A, 0x7C62000C),
    ),
    ("34kc", "o32", ("-mmt",)): (
        """dmt $2
fork $2,$3,$4
mftr $2,$3,1,0,0
yield $2,$3
""",
        (0x41620BC1, 0x7C641008, 0x41031020, 0x7C601009),
    ),
    ("m14k", "o32", ("-mmcu",)): (
        """aclr 7,-2048($4)
aset 1,2047($3)
iret
""",
        (0x04877800, 0x046797FF, 0x42000038),
    ),
    ("i6400", "n64", ("-mcrc", "-mginv")): (
        """crc32b $2,$3,$2
crc32cd $2,$3,$2
ginvi $3
ginvt $3,2
""",
        (0x7C62000F, 0x7C6201CF, 0x7C60003D, 0x7C6002BD),
    ),
    ("r3900", "o32", ()): (
        """mult $2,$3,$4
madd $2,$3,$4
""",
        (0x00641018, 0x70641000),
    ),
    ("r5900", "o32", ()): (
        """multu $2,$3,$4
madd1 $2,$3,$4
""",
        (0x00641019, 0x70641020),
    ),
    ("vr4130", "n64", ()): (
        """maccu $2,$3,$4
dmacchis $2,$3,$4
""",
        (0x00641068, 0x00641629),
    ),
    ("vr5400", "n64", ()): (
        """macc $2,$3,$4
msachiu $2,$3,$4
""",
        (0x00641158, 0x006413D9),
    ),
    ("gs464e", "n64", ("-mdspr2",)): (
        """dpau.h.obl $ac1,$3,$4
dpaq_sa.l.pw $ac1,$3,$4
""",
        (0x7C6408F4, 0x7C640B34),
    ),
    ("loongson2f", "n64", ()): (
        """mult.g $2,$3,$4
dmodu.g $2,$3,$4
madd.s $f2,$f4,$f6
nmsub.d $f2,$f4,$f6
""",
        (0x70641010, 0x7064101F, 0x72062098, 0x7226209B),
    ),
}


def flags(cpu, abi, little=False):
    arch = "mips64" if abi == "n64" else "mips"
    return ("-target", f"{arch}{'el' if little else ''}-unknown-elf",
            f"-march={cpu}", f"-mabi={abi}")


gnu = shutil.which("mips64-elf-as")
for (cpu, abi, optional), (program, expected) in cases.items():
    source = out / f"{cpu}.s"
    source.write_text(".text\n.set noreorder\n" + program)
    for little in (False, True):
        label = f"{cpu}-{'le' if little else 'be'}"
        obj = out / f"{label}.o"
        run(assembler, *flags(cpu, abi, little), source, "-o", obj)
        words = text_words(obj)[:len(expected)]
        assert words == expected, (label, tuple(map(hex, words)), tuple(map(hex, expected)))
        if gnu:
            oracle = out / f"{label}.gnu.o"
            run(gnu, "-EL" if little else "-EB", "-64" if abi == "n64" else "-32",
                f"-march={cpu}", *optional, source, "-o", oracle)
            assert text_words(oracle)[:len(expected)] == expected, label

micro_cases = (
    ("interaptiv-mr2", "-mdspr2",
     "absq_s.ph $2,$3\nadduh.qb $2,$3,$4\ndpaq_s.w.ph $ac1,$3,$4\ninsv $2,$3\n"
     "rddsp $2\nlbux $2,$3($4)\nbposge32 target\nnop32\ntarget: .insn\nnop32\n",
     (0x0043113C, 0x0083114D, 0x008342BC, 0x0043413C,
      0x004FC67C, 0x00641225, 0x4360FFFE, 0, 0)),

    ("interaptiv", "-mmt", "dmt $2\nfork $2,$3,$4\nmftr $2,$3,1,0,0\nyield $2,$3\n",
     (0x0040057C, 0x00831027, 0x0062040E, 0x006209BC)),
    ("m14k", "-mmcu", "aclr 7,-2048($4)\naset 1,2047($3)\niret\n",
     (0x20E4B800, 0x202337FF, 0x0000D37C)),
)
for cpu, option, program, expected in micro_cases:
    source = out / f"{cpu}-micro.s"
    source.write_text(".text\n.set noreorder\n.set micromips\n" + program)
    for little in (False, True):
        obj = out / f"{cpu}-micro-{little}.o"
        run(assembler, *flags(cpu, "o32", little), source, "-o", obj)
        assert text_words(obj, micro=True)[:len(expected)] == expected, (cpu, little)
        if gnu:
            oracle = out / f"{cpu}-micro-{little}.gnu.o"
            run(gnu, "-EL" if little else "-EB", "-32", f"-march={cpu}",
                option, source, "-o", oracle)
            assert text_words(oracle, micro=True)[:len(expected)] == expected, (cpu, little)
    run(assembler, *flags("24kc", "o32"), source, "-o", out / "micro-reject.o",
        reject=r"dmt|aclr|absq_s.ph")

llvm_mc = shutil.which("llvm-mc")
if llvm_mc:
    source = out / "octeon-llvm.s"
    source.write_text(".text\n.set noreorder\nbaddu $2,$3,$4\ndmul $2,$3,$4\nexts $2,$3,7,4\n")
    for little in (False, True):
        oracle = out / f"octeon-llvm-{little}.o"
        target = "mips64el" if little else "mips64"
        run(llvm_mc, f"--triple={target}-unknown-elf", "--mcpu=octeon", "--filetype=obj",
            source, "-o", oracle)
        assert text_words(oracle) == (0x70641028, 0x70641003, 0x706221FA)

for cpu, abi, spelling, diagnostic in (
    ("mips64r2", "n64", "baddu $2,$3,$4", r"baddu"),
    ("octeon", "n64", "saa $3,($4)", r"saa"),
    ("octeon2", "n64", "seqi $2,$3,512", r"512|immediate"),
    ("octeon2", "n64", "ldc2 $2,0($4)", r"ldc2"),
    ("octeon2", "n64", "saad $3,8($4)", r"saad|offset"),
    ("24kec", "o32", "adduh.qb $2,$3,$4", r"adduh.qb"),
    ("p5600", "o32", "adduh.qb $2,$3,$4", r"adduh.qb"),
    ("74kf", "o32", "extr.w $2,$ac4,5", r"\$ac"),
    ("24kc", "o32", "fork $2,$3,$4", r"fork"),
    ("24kc", "o32", "iret", r"iret"),
    ("mips64r6", "n64", "crc32b $2,$3,$2", r"crc32b"),
    ("i6400", "n64", "crc32b $2,$3,$4", r"rt-input|crc32b"),
    ("r3000", "o32", "mult $2,$3,$4", r"mult"),
    ("vr4300", "n64", "macc $2,$3,$4", r"macc"),
    ("loongson3a", "n64", "dpaq_sa.l.pw $ac1,$3,$4", r"dpaq_sa.l.pw"),
):
    source = out / "reject.s"
    source.write_text(".text\n.set noreorder\n" + spelling + "\n")
    run(assembler, *flags(cpu, abi), source, "-o", out / "reject.o", reject=diagnostic)

builtins = (
    ("octeon2", "n64", "global u32 f(in u64 x) { u32 r; $::_dpop(r, x); return r; }", "dpop"),
    ("74kf", "o32", "global u32 f(in u32 x, in u32 y) { u32 r; $::_adduh_qb(r, x, y); return r; }", "adduh.qb"),
    ("m14k", "o32", "global void f(in u8 *x) { $::_aset(3, *x); }", "aset"),
    ("34kc", "o32", "global u32 f(in u32 x) { u32 r; $::_yield(r, x); return r; }", "yield"),
    ("vr5400", "o32", "global i32 f(in i32 x, in i32 y) { i32 r; $::_macc(r, x, y); return r; }", "macc"),
    ("loongson2f", "n64", "global i64 f(in i64 x, in i64 y) { i64 r; $::_dmult_g(r, x, y); return r; }", "dmult.g"),
    ("loongson2f", "n64", "global f32 f(in f32 a, in f32 b, in f32 c) { f32 r = c; $::_madd_s(r, a, b); return r; }", "madd.s"),
    ("gs464e", "n64", "global void f(in u64 a, in u64 b) { $::_dpau_h_obl(1, a, b); }", "dpau.h.obl"),
    ("i6400", "n64", "global u32 f(in u32 x, in u32 y) { u32 r = x; $::_crc32b(r, y); return r; }", "crc32b"),
    ("r3900", "o32", "global i32 f(in i32 x, in i32 y) { i32 r; $::_mult(r, x, y); return r; }", "mult"),
)
for cpu, abi, code, mnemonic in builtins:
    source = out / f"{cpu}-{mnemonic}-builtin.x"
    source.write_text(code + "\n")
    for little in (False, True):
        obj = out / f"{cpu}-{mnemonic}-builtin-{little}.o"
        options = flags(cpu, abi, little)
        assembly = run(compiler, *options, "-O2", "-S", source, "-o", "-")
        assert re.search(r"\s" + re.escape(mnemonic) + r"\s", assembly), assembly
        run(compiler, *options, "-O2", "-c", source, "-o", obj)
        assert any(text_words(obj))

source = out / "builtin-reject.x"
source.write_text("global u32 f(in u64 x) { u32 r; $::_dpop(r, x); return r; }\n")
run(compiler, *flags("mips64r2", "n64"), "-c", source, "-o", out / "builtin-reject.o",
    reject=r"dpop.*octeon|octeon.*dpop")
