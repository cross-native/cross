# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Pass vectors and records between Cross and C functions under the C ABIs.

usage: c_interop.py CC AS LD WORK ARCHITECTURE
"""
import shutil
import subprocess
import sys
from pathlib import Path

cc, assembler, ld, directory, architecture = sys.argv[1:]
work = Path(directory)
work.mkdir(parents=True, exist_ok=True)

SMALL = {"b2": ("u8", 2), "b4": ("u8", 4), "h2": ("i16", 4)}
PAIRS = {"b8": ("u8", 8), "h4": ("i16", 8)}
WORDS = {"w2": ("u32", 8), "f2": ("f32", 8)}
QUADS = {"w4": ("u32", 16), "f4": ("f32", 16), "d2": ("f64", 16), "l2": ("i64", 16)}
EVERY = {**SMALL, **PAIRS, **WORDS, **QUADS}
WIDE = {"q1": ("i128", 0)}
# Fields, and the type above that the C compiler must share.
RECORDS = {"Quad": ("w4 v;", "w4"), "Row": ("f4 a; f4 b;", "f4"), "Two": ("f2 a; f2 b;", "f2"), "Tiny": ("b4 v;", "b4"),
           "Wide": ("q1 v; i64 w; i64 x;", "q1"), "Single": ("f32 v;", None), "Double": ("f64 v;", None),
           "One": ("f32 v[1];", None), "Long": ("i64 v;", None), "Pair": ("i32 a; f32 b;", None), "Five": ("u8 v[5];", None),
           "Six": ("i16 a; i16 v[2];", None), "Large": ("i64 a; i32 b[4];", None)}

MIPS = "-ffreestanding -mno-abicalls -fno-pic -G0"
# ABI: options of Cross, start code, emulator, a C function attribute, and
# for each C compiler its command and the vectors on which it is followed.
START = {
    "riscv": "call test_main\nli a7,93\necall",
    "x86_64": "call test_main\nmovl %eax,%edi\nmovl $60,%eax\nsyscall",
    "aarch64": "bl test_main\nmov x8,#93\nsvc #0",
    "arm": "bl test_main\nmov r7,#1\nsvc #0",
    "powerpc": "stwu 1,-16(1)\nbl test_main\nli 0,1\nsc",
    "mips": ".set noreorder\naddiu $sp,$sp,-64\njal test_main\nnop\nmove $a0,$v0\nli $v0,4001\nsyscall",
    "mips64": ".set noreorder\ndaddiu $sp,$sp,-64\njal test_main\nnop\nmove $a0,$v0\nli $v0,5058\nsyscall",
}
CASES = {
    "riscv": [
        (abi, f"-target riscv{bits}-unknown-linux-gnu -march=rv{bits}imac", "riscv", [f"qemu-riscv{bits}"], "",
         {"riscv64-linux-gnu-gcc": (flags, {}), "clang": (f"-target riscv{bits}-linux-gnu " + flags, {})})
        for bits, abi in [(32, "ilp32"), (64, "lp64")]
        for flags in [f"-march=rv{bits}imac -mabi={abi} -fno-pic -msmall-data-limit=0 -ffreestanding"]
    ],
    "x86_64": [
        ("sysv_abi", "-target x86_64-unknown-linux-gnu", "x86_64", [], "",
         {"gcc": ("-ffreestanding -fno-pie", {**EVERY, **WIDE}),
          "clang": ("-target x86_64-linux-gnu -ffreestanding", {**EVERY, **WIDE})}),
        ("ms_abi", "-target x86_64-unknown-linux-gnu", "x86_64", [], "__attribute__((ms_abi))",
         {"gcc": ("-ffreestanding -fno-pie", {**EVERY, **WIDE}),
          "clang": ("-target x86_64-linux-gnu -ffreestanding", {**QUADS, **WIDE})}),
    ],
    "aarch64": [
        ("aapcs64", "-target aarch64-unknown-linux-gnu", "aarch64", ["qemu-aarch64"], "",
         {"aarch64-none-elf-gcc": ("-ffreestanding", {**EVERY, **WIDE}),
          "clang": ("-target aarch64-linux-gnu -ffreestanding", {**PAIRS, **WORDS, **QUADS, **WIDE})}),
    ],
    "arm": [
        ("aapcs", "-target armv7-none-eabi", "arm", ["qemu-arm", "-cpu", "cortex-a9"], "",
         {"arm-none-eabi-gcc": ("-march=armv7-a -mfloat-abi=soft -marm -ffreestanding", EVERY),
          "clang": ("-target armv7-none-eabi -mfloat-abi=soft -marm -ffreestanding", {**WORDS, **QUADS})}),
        ("aapcs_vfp", "-target armv7-none-eabi -mneon", "arm", ["qemu-arm", "-cpu", "cortex-a9"], "",
         {"arm-none-eabi-gcc": ("-march=armv7-a -mfpu=neon -mfloat-abi=hard -marm -ffreestanding", EVERY),
          "clang": ("-target armv7-none-eabihf -mfpu=neon -marm -ffreestanding", {**WORDS, **QUADS})}),
    ],
    "mips": [
        ("o32", "-target mips-unknown-linux-gnu -march=mips32r2", "mips", ["qemu-mips", "-cpu", "24Kf"], "",
         {"mips64-elf-gcc": ("-mabi=32 -march=mips32r2 -mfp32 " + MIPS, EVERY),
          "clang": ("-target mips-linux-gnu -march=mips32r2 " + MIPS, EVERY)}),
        ("n64", "-target mips64-unknown-linux-gnu -march=mips64r2", "mips64",
         ["qemu-mips64", "-cpu", "MIPS64R2-generic"], "",
         {"mips64-elf-gcc": ("-mabi=64 -march=mips64r2 " + MIPS, {**EVERY, **WIDE}),
          "clang": ("-target mips64-linux-gnu -march=mips64r2 " + MIPS, {**PAIRS, **WORDS, **QUADS})}),
        ("eabi32", "-target mips-unknown-elf -march=mips32r2", "mips", ["qemu-mips", "-cpu", "24Kf"], "",
         {"mips64-elf-gcc": ("-mabi=eabi -mgp32 -march=mips32r2 -mfp32 " + MIPS, EVERY)}),
    ],
    # Both PowerPC ABIs leave vectors without a convention.
    "powerpc": [
        ("sysv_ppc", "-target powerpc-unknown-linux-gnu", "powerpc", ["qemu-ppc"], "",
         {"powerpc-eabi-gcc": ("-mcall-sysv -mno-eabi -msdata=none -maix-struct-return -ffreestanding", {}),
          "clang": ("-target powerpc-linux-gnu -ffreestanding", {})}),
        ("eabi_ppc", "-target powerpc-none-eabi", "powerpc", ["qemu-ppc"], "",
         {"powerpc-eabi-gcc": ("-meabi -msdata=none -ffreestanding", {})}),
    ],
}


def unnamed(abi, compiler, name):
    """Whether NAME can be an unnamed argument there."""
    if abi == "ms_abi" and compiler == "gcc":
        return False  # GCC for Linux reads a record in place of its address.
    if abi == "sysv_ppc" and compiler == "clang":
        return False  # Clang's own reader of records fails.
    if abi == "aapcs64" and compiler != "clang" and name in ("Quad", "Row", "Two"):
        return False  # GCC 16 reads a record of vectors before storing it.
    if abi == "o32" and compiler == "clang" and name in SMALL:
        return False  # Clang reads a vector below a slot from its other end.
    return True


def functions(types, me, peer, linkage, attribute, reads):
    """The same functions for both languages: ME defines them and calls PEER's."""
    text, calls = "", ""
    first, after = "VA_LIST ap; VA_START(ap, a); ", "VA_END(ap); "
    if me == "x":
        first = after = ""
    for number, name in enumerate(types):
        kind = f"struct {name}" if name in RECORDS else name
        letters = "abcdefghi"
        many = ", ".join(f"{kind} {letter}" for letter in letters)
        signatures = [f"{kind} {{0}}_echo_{name}(i32 x, {kind} a, {kind} b)",
                      f"i32 {{0}}_spread_{name}(i32 x, {kind} a, f64 y, {kind} b)",
                      f"i32 {{0}}_many_{name}({many})",
                      f"i32 {{0}}_stacked_{name}(i64 p, i64 q, i64 r, i64 s, i64 t, i64 u, i64 v, i64 w, i64 y, {kind} a, i32 z)"]
        checks = ["return x == 3 ? b : a;",
                  "return x != 7 || differs(&y, 8, 3) || differs(&a, (u32)sizeof(a), 1) || differs(&b, (u32)sizeof(b), 2);",
                  "return " + " || ".join(f"differs(&{l}, (u32)sizeof({l}), {i + 1})" for i, l in enumerate(letters)) + ";",
                  "return differs(&y, 8, 3) || z != 6 || differs(&a, (u32)sizeof(a), 1);"]
        for signature, body in zip(signatures, checks):
            result, rest = signature.split(" {0}")
            text += f"{linkage}{result} {attribute} {peer}{rest};\n"
            text += f"{linkage}{result} {attribute} {me}{rest} {{ {body} }}\n"
        fills = " ".join(f"{kind} {l}; fill(&{l}, (u32)sizeof({l}), {i + 1});" for i, l in enumerate(letters))
        calls += (f"    {{ {fills} f64 y; fill(&y, 8, 3); i64 w; fill(&w, 8, 3);\n      {kind} r = {peer}_echo_{name}(3, a, b);\n"
                  f"      if (differs(&r, (u32)sizeof(r), 2)) return {number + 1};\n"
                  f"      if ({peer}_spread_{name}(7, a, y, b)) return {number + 28};\n"
                  f"      if ({peer}_many_{name}({', '.join(letters)})) return {number + 55};\n"
                  f"      if ({peer}_stacked_{name}(w, w, w, w, w, w, w, w, w, a, 6)) return {number + 82};\n")
        if reads(name):
            # Registers run out at different places before and in a value.
            kinds = [kind, "i32", kind, "f64", kind, "i64", kind, kind, "i32"]
            text += f"{linkage}{kind} {attribute} {peer}_rest_{name}(i32 x, {kind} a, ...);\n"
            binding = '[[variadic(void *ap "va_list")]] ' if me == "x" else ""
            values = " ".join(f"{k} v{i} = VA_ARG(ap, {k});" for i, k in enumerate(kinds))
            bad = " || ".join(["differs(&a, (u32)sizeof(a), 1)"] + [f"differs(&v{i}, (u32)sizeof(v{i}), {i + 2})" for i in range(len(kinds))])
            text += f"{binding}{linkage}{kind} {attribute} {me}_rest_{name}(i32 x, {kind} a, ...) {{ {first}{values} {after}return {bad} ? a : v7; }}\n"
            calls += "      " + " ".join(f"{k} v{i}; fill(&v{i}, (u32)sizeof(v{i}), {i + 2});" for i, k in enumerate(kinds))
            calls += (f"\n      {kind} s = {peer}_rest_{name}(5, a, {', '.join(f'v{i}' for i in range(len(kinds)))});\n"
                      f"      if (differs(&s, (u32)sizeof(s), 9)) return {number + 109};\n")
        calls += "    }\n"
    return text + f"{linkage}i32 {attribute} {me}_calls({'void' if me == 'c' else ''}) {{\n{calls}    return 0;\n}}\n"


def source(types, language, attribute, reads):
    vector = "[[vector_size({})]]" if language == "x" else "__attribute__((vector_size({})))"
    head = "" if language == "x" else (
        "typedef unsigned char u8; typedef short i16; typedef int i32; typedef unsigned u32;\n"
        "typedef long long i64; typedef float f32; typedef double f64;\n"
        "void *memcpy(void *to, const void *from, __SIZE_TYPE__ n) {\n    volatile u8 *d = to; const volatile u8 *s = from;\n"
        "    while (n--) *d++ = *s++;\n    return to;\n}\n")
    if language == "c" and "q1" in types: head += "typedef __int128 i128;\n"
    head += "".join(f"typedef {element} {name} {vector.format(size) if size else ''};\n" for name, (element, size) in types.items())
    records = {name: fields for name, (fields, member) in RECORDS.items() if member is None or member in types}
    head += "".join(f"struct {name} {{ {fields} }};\n" for name, fields in records.items())
    head += """static u8 pattern(u32 at, u32 kind) { return (u8)(0x30 + ((kind * 7 + at * 3) & 31)); }
static void fill(void *p, u32 size, u32 kind) {
    u8 *to = (u8 *)p;
    for (u32 i = 0; i < size; ++i) to[i] = pattern(i, kind);
}
static i32 differs(const void *p, u32 size, u32 kind) {
    const u8 *from = (const u8 *)p;
    for (u32 i = 0; i < size; ++i) if (from[i] != pattern(i, kind)) return 1;
    return 0;
}
"""
    me, peer = ("x", "c") if language == "x" else ("c", "x")
    if language == "x":
        head += "#define VA_ARG(ap, T) $::variadic_next(ap, T)\n"
    else:
        builtin = "__builtin_ms_va" if attribute else "__builtin_va"
        head += (f"#define VA_LIST {builtin}_list\n#define VA_START {builtin}_start\n#define VA_END {builtin}_end\n"
                 "#define VA_ARG(ap, T) __builtin_va_arg(ap, T)\n")
    head += functions([*types, *records], me, peer, "global " if language == "x" else "", attribute, reads)
    if language == "c":
        head += f"i32 {attribute} x_calls(void);\ni32 test_main(void) {{ i32 bad = c_calls(); return bad ? bad : x_calls() ? 255 : 0; }}\n"
    return head


def run(*command):
    result = subprocess.run([str(part) for part in command], capture_output=True, text=True, timeout=120)
    if result.returncode:
        sys.exit(f"{' '.join(str(part) for part in command)}: {result.returncode}\n{result.stderr[:2000]}")


tested = 0
for abi, options, start, emulator, attribute, compilers in CASES[architecture]:
    if emulator and not shutil.which(emulator[0]):
        continue
    options = options.split()
    entry = work / f"{abi}.s"
    entry.write_text(f".text\n.globl _start\n_start:\n{START[start]}\n")
    selected = ["-mabi=" + abi] if architecture == "mips" else []
    run(assembler, *options, *selected, entry, "-o", work / f"{abi}-start.o")
    for compiler, (flags, types) in compilers.items():
        if not shutil.which(compiler):
            continue
        stem = work / f"{abi}-{'clang' if compiler == 'clang' else 'gcc'}"
        def reads(name): return unnamed(abi, compiler, name)
        stem.with_suffix(".c").write_text(source(types, "c", attribute, reads))
        stem.with_suffix(".x").write_text(source(types, "x", "", reads))
        run(compiler, *flags.split(), "-O2", "-w", "-fno-builtin", "-fno-stack-protector", "-c",
            stem.with_suffix(".c"), "-o", f"{stem}-c.o")
        for level in ("-O0", "-O2"):
            run(cc, *options, "-mabi=" + abi, level, "-fcheck-machine-writes", "-c",
                stem.with_suffix(".x"), "-o", f"{stem}-x.o")
            program = f"{stem}{level}"
            run(ld, work / f"{abi}-start.o", f"{stem}-c.o", f"{stem}-x.o", "-o", program)
            run(*emulator, program)
            tested += 1
if not tested:
    print("no C compiler or emulator for", architecture)
    sys.exit(77)
print(tested, "programs")
