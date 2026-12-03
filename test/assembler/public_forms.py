# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare instruction bytes and ELF relocation fields with independent assemblers."""

import json
from pathlib import Path
import shutil
import subprocess
import sys

target, cross_as, mc, readobj, output = sys.argv[1:]
out = Path(output)
out.mkdir(parents=True, exist_ok=True)


def object_fields(path):
    raw = path.read_bytes()
    (info,) = json.loads(subprocess.check_output([readobj, "--elf-output-style=JSON", "-S", "-r", path]))
    sections = {s["Section"]["Index"]: s["Section"] for s in info["Sections"]}
    fields = []
    for section in sections.values():
        if section["Name"]["Name"] in (".text", ".data") and section["Size"]:
            start = section["Offset"]
            fields.append((section["Name"]["Name"], raw[start : start + section["Size"]].hex()))
    for group in info.get("Relocations", []):
        section = sections[sections[group["SectionIndex"]]["Info"]]["Name"]["Name"]
        for entry in group["Relocs"]:
            r = entry["Relocation"]
            fields.append((section, r["Offset"], r["Type"]["Name"], r["Symbol"]["Name"], r.get("Addend", 0)))
    return fields


def reject(triple, lines, flags=()):
    for source in lines:
        result = subprocess.run(
            [cross_as, "-target", triple, *flags, "-o", out / "invalid.o", "-"],
            input=source + "\n",
            text=True,
            capture_output=True,
        )
        if result.returncode == 0 or "error:" not in result.stderr:
            raise AssertionError(f"expected a diagnostic for {source!r}: {result.stderr}")


def compare(label, lines, triple, cross=(), reference=None):
    source = out / (label + ".s")
    source.write_text("\n".join(lines) + "\n")
    objects = []
    for name, command in [
        ("cross", [cross_as, "-target", triple, *cross]),
        ("reference", reference or [mc, "-triple=" + triple, "-filetype=obj"]),
    ]:
        obj = out / (label + "-" + name + ".o")
        subprocess.run([*command, source, "-o", obj], check=True)
        fields = object_fields(obj)
        # GAS appends relaxed x86 branch relocations after the ordinary fixups.
        if label == "gnu-boot":
            fields.sort(key=lambda row: (row[0], row[1] if len(row) > 2 else -1))
        objects.append(fields)
    if objects[0] != objects[1]:
        for i, (a, b) in enumerate(zip(*objects)):
            if a == b:
                continue
            if len(a) == len(b) == 2:
                pos = (
                    next((j for j, (x, y) in enumerate(zip(a[1], b[1])) if x != y), min(len(a[1]), len(b[1])))
                    // 2
                )
                raise AssertionError(
                    f"{label}: {a[0]} differs at byte {pos}: "
                    f"{a[1][2 * pos : 2 * pos + 20]} vs {b[1][2 * pos : 2 * pos + 20]}"
                )
            raise AssertionError(f"{label}: relocation {i}: {a} vs {b}")
        raise AssertionError(f"{label}: different number of section/relocation records")
    print(f"{label}: {len(lines)} source lines matched")


def x86():
    triple = "x86_64-unknown-linux-gnu"
    att, intel = [], [".intel_syntax noprefix"]

    def add(mnemonic, *operands, att_name=None):
        att.append((att_name or mnemonic) + " " + ", ".join(a for a, _ in reversed(operands)))
        intel.append(mnemonic + " " + ", ".join(b for _, b in operands))

    def reg(s):
        return "%" + s, s

    def imm(n):
        return "$" + str(n), str(n)

    def mem(width="", disp=17):
        return f"{disp}(%r13,%rcx,4)", (width + " ptr " if width else "") + f"[r13+rcx*4+{disp}]"

    for name in (
        "lgdt",
        "lidt",
        "sgdt",
        "sidt",
        "invlpg",
        "fxsave",
        "xsave64",
        "xsaveopt",
        "xsavec",
        "xsaves",
        "xrstor",
        "xrstors64",
    ):
        add(name, mem())
    for name in ("lldt", "ltr", "lmsw", "verr", "verw"):
        add(name, reg("cx"))
        add(name, mem("word"))
    for gpr, suffix, width in [("ax", "w", "word"), ("r9d", "l", "dword"), ("r10", "q", "qword")]:
        for name in ("rdrand", "rdseed", "smsw", "str", "sldt"):
            add(name, reg(gpr))
        for name in ("bt", "bts", "btr", "btc"):
            add(name, mem(width), imm(7), att_name=name + suffix)
            add(name, mem(width), reg(gpr), att_name=name + suffix)
        for name in ("shld", "shrd"):
            for count in [reg("cl"), imm(3)]:
                add(name, mem(width), reg(gpr), count, att_name=name + suffix)
        for name in ("lar", "lsl"):
            add(name, reg(gpr), reg("cx"))
        add("movbe", reg(gpr), mem(width))
        add("movbe", mem(width), reg(gpr))
    for special in ("cr0", "cr3", "cr8", "dr2", "dr7"):
        for gpr in ("rax", "r13"):
            add("mov", reg(gpr), reg(special))
            add("mov", reg(special), reg(gpr))
    for name in ("andn", "mulx", "pdep", "pext"):
        for a, b, w in [("ebx", "ecx", "dword"), ("r10", "r11", "qword")]:
            add(name, reg(a), reg(b), mem(w))
    for name in ("bextr", "bzhi", "shlx", "shrx", "sarx"):
        add(name, reg("r10"), mem("qword"), reg("rcx"))
    for name in ("blsi", "blsr", "blsmsk"):
        add(name, reg("r9d"), mem("dword"))
    add("rorx", reg("rax"), mem("qword"), imm(17))
    for src, dst, suf in [("bl", "eax", "b"), ("bx", "eax", "w"), ("ecx", "eax", "l"), ("r12", "r11", "q")]:
        add("crc32", reg(dst), reg(src), att_name="crc32" + suf)
    for suffix, acc in [("b", "al"), ("w", "ax"), ("l", "eax")]:
        for port in [reg("dx"), imm(77)]:
            add("in", reg(acc), port, att_name="in" + suffix)
            add("out", port, reg(acc), att_name="out" + suffix)
    for name in (
        "aesenc",
        "aesenclast",
        "aesdec",
        "aesdeclast",
        "aesimc",
        "sha1nexte",
        "sha1msg1",
        "sha1msg2",
        "sha256msg1",
        "sha256msg2",
    ):
        for src in [reg("xmm7"), mem("xmmword")]:
            add(name, reg("xmm10"), src)
    for name in ("aeskeygenassist", "pclmulqdq", "sha1rnds4", "pcmpistri", "pcmpestrm"):
        add(name, reg("xmm9"), mem("xmmword"), imm(3))
    for name in ("paddw", "packsswb", "phaddw", "pmulhw", "pandn"):
        add(name, reg("mm1"), reg("mm3"))
        add(name, reg("mm4"), mem("qword"))
    for name in ("vaddps", "vpaddw", "vpsllvd", "vfmadd132ps"):
        for r, w in [("xmm", "xmmword"), ("ymm", "ymmword")]:
            add(name, reg(r + "4"), reg(r + "3"), mem(w))
    for name in ("vmaskmovps", "vmaskmovpd", "vpmaskmovd", "vpmaskmovq"):
        for r, w in [("xmm", "xmmword"), ("ymm", "ymmword")]:
            add(name, reg(r + "8"), reg(r + "3"), mem(w))
            add(name, mem(w), reg(r + "3"), reg(r + "8"))
    for name, r, idx, w in [
        ("vpgatherdd", "ymm", "ymm", "dword"),
        ("vgatherqps", "xmm", "ymm", "dword"),
        ("vpgatherdq", "ymm", "xmm", "qword"),
        ("vgatherqpd", "ymm", "ymm", "qword"),
    ]:
        add(name, reg(r + "2"), (f"16(%r13,%{idx}4,4)", f"{w} ptr [r13+{idx}4*4+16]"), reg(r + "3"))
    add(
        "vaddps",
        ("%zmm21 {%k3} {z}", "zmm21{k3}{z}"),
        reg("zmm22"),
        ("64(%rax){1to16}", "dword ptr [rax+64]{1to16}"),
    )
    for vector, width, lanes in [("xmm", "xmmword", 4), ("ymm", "ymmword", 8), ("zmm", "zmmword", 16)]:
        dst = (f"%{vector}17{{%k3}}{{z}}", f"{vector}17{{k3}}{{z}}")
        src = reg(vector + "18")
        broadcast = (f"64(%r13){{1to{lanes}}}", f"dword ptr [r13+64]{{1to{lanes}}}")
        add("valignd", dst, src, broadcast, imm(2))
        add("vpexpandb", dst, mem(width, 64))
        add("vpcompressb", (f"64(%r13){{%k3}}", f"{width} ptr [r13+64]{{k3}}"), src)
        add("vfpclassps", ("%k2{%k3}", "k2{k3}"), broadcast, imm(7), att_name="vfpclassps" + vector[0])
        add("vcvtps2qq", dst, (f"64(%r13){{1to{lanes // 2}}}", f"dword ptr [r13+64]{{1to{lanes // 2}}}"))
    add("vcmpph", ("%k1{%k2}", "k1{k2}"), reg("zmm19"), ("64(%rax){1to32}", "word ptr [rax+64]{1to32}"), imm(6))
    add("mov", reg("eax"), ("$external+4", "OFFSET external+4"))
    add("mov", reg("rcx"), ("external+8(%rip)", "qword ptr [rip+external+8]"))
    add("call", ("external", "external"))
    add("int", imm(3))
    add("int", imm(128))
    for a, b in [
        ("rep movsl", "rep movsd"),
        ("repe cmpsw", "repe cmpsw"),
        ("repne scasb", "repne scasb"),
        ("rep movsb %fs:(%rsi),%es:(%rdi)", "rep movsb byte ptr [rdi],byte ptr fs:[rsi]"),
        ("lock addw %cx,%gs:(%eax)", "lock add word ptr gs:[eax],cx"),
        ("lock cmpxchg8b (%r13)", "lock cmpxchg8b qword ptr [r13]"),
        ("lock cmpxchg16b (%r12)", "lock cmpxchg16b xmmword ptr [r12]"),
        ("fsub %st,%st(3)", "fsubr st(3),st"),
        ("fldl (%rax)", "fld qword ptr [rax]"),
        ("fstpt (%rax)", "fstp tbyte ptr [rax]"),
        ("vminps {sae},%zmm19,%zmm18,%zmm17{%k3}{z}", "vminps zmm17{k3}{z},zmm18,zmm19,{sae}"),
        ("vaddps {rd-sae},%zmm19,%zmm18,%zmm17{%k3}{z}", "vaddps zmm17{k3}{z},zmm18,zmm19,{rd-sae}"),
        ("iretq", "iretq"),
        ("sysretq", "sysretq"),
    ]:
        att.append(a)
        intel.append(b)
    for name in ("hlt", "cli", "sti", "swapgs", "syscall", "cpuid", "rdmsr", "wrmsr"):
        add(name)
    for name in ("vmovss", "vmovsd"):
        add(name, reg("xmm1"), reg("xmm2"), reg("xmm11"))
    add("vmovq", reg("xmm1"), reg("xmm10"))
    compare(
        "att",
        att
        + [
            "cs jnz 1f",
            "1:",
            "lock xchgq %r10,(%rax)",
            "inb $0x60",
            "outl %dx",
            "inw (%dx),%ax",
            "outb %al,(%dx)",
            "rsm",
            "clzero",
            "loopnz 1b",
            "lcall *(%r13)",
            "pclmulhqlqdq %xmm3,%xmm7",
            "vpclmullqhqdq %xmm3,%xmm7,%xmm8",
        ],
        triple,
    )
    compare("intel", intel + [".att_syntax prefix", "movq %rax,%rbx"], triple)
    gnu = shutil.which("x86_64-linux-gnu-as")
    if gnu:
        compare(
            "intel-prefix",
            [
                ".intel_syntax prefix",
                "mov %r10,QWORD PTR %gs:[%rax+%rcx*8-16]",
                "mov %rdx,OFFSET target",
                ".att_syntax",
                "target: ret",
            ],
            triple,
            reference=[gnu],
        )

        compare(
            "gnu-boot",
            [
                ".code16",
                "feni",
                "fdisi",
                "fsetpm",
                "ud0 %eax,%ecx",
                "int1",
                "data32 push $0x123456",
                "data32 call external",
                "data32 jmp external",
                "cs jnz 1f",
                "leavel",
                "1:",
                ".intel_syntax noprefix",
                "jmp 8:target",
                "call far ptr 8:target",
                "ljmp 8,target",
                "jmp far ptr [bx]",
                "target: ret",
                "call 0x1234",
                "jmp short target",
                ".code32",
                "data16 jmp target",
                "push fs",
                "mov cx,es",
                "iret",
                ".code64",
                "pop gs",
                "iret",
                ".att_syntax",
                "pcmpestril $3,%xmm4,%xmm1",
            ],
            triple,
            reference=[gnu],
        )
    reject(
        triple,
        [
            ".code16\nmov %al,%r8b",
            ".code32\nrex64 jmp 1f\n1:",
            ".code32\nmov (%rip),%eax",
            "mov (%bx),%dx",
            ".code16\nmov (%bx,%bp),%ax",
            ".intel_syntax noprefix\ninc [rax]",
            ".intel_syntax prefix\nmov %eax, [%rax+%rcx*3]",
            "lock add %rax,%rcx",
            "lock add (%rax),%rcx",
            "addr16 mov (%rax),%ecx",
            ".reloc 0,R_MIPS_32,x",
            ".reloc undefined,R_X86_64_NONE",
            ".reloc -1,R_X86_64_NONE",
        ],
    )
    modes = []
    unsigned_displacements = []
    for mode in (16, 32):
        modes += [
            f".code{mode}",
            "cli",
            "lgdt desc",
            "mov %cr0,%eax",
            "or $1,%ax",
            "mov %eax,%cr0",
            "ljmp $8,$entry",
            "call entry",
            "mov %ax,%ds",
            "push %ds",
            "pop %fs",
            "pusha",
            "popa",
            "push $1234",
            "pushl $123456",
            "inc %ax",
            "dec %ecx",
            "iret",
            "retw",
            "movw desc,%ax",
            "movl %eax,desc",
            "jcxz 2f",
            "jecxz 2f",
            "2: jmp 1f",
            ".space 142",
            "1:",
            ".p2align 4",
        ]
        unsigned_displacements.append(f".code{mode}")
        for address in (
            "(%bx,%si)",
            "(%bx,%di)",
            "(%bp,%si)",
            "(%bp,%di)",
            "(%si)",
            "(%di)",
            "(%bp)",
            "(%bx)",
            "(%ecx)",
            "(%esp,%esi,4)",
        ):
            for disp in ("", "-128", "128", "desc+2"):
                for op in ("movw " + disp + address + ",%dx", "addl $5," + disp + address):
                    if disp == "desc+2" and "%e" in address:
                        unsigned_displacements.append(op)
                    else:
                        modes.append(op)
    modes += [".code64", "entry: ret", "desc: .quad 0"]
    compare("modes", modes, triple)
    if gnu:
        # A 32-bit effective address wraps and is zero-extended in long mode.
        compare("address32", unsigned_displacements, triple, reference=[gnu])


def mips():
    classic = []
    for g in (2, 14, 30):
        for c in (0, 5, 31):
            for name in ("mfc2", "mtc2"):
                classic += [f"{name} ${g},${c}", f"{name} ${g},${c},7"]
            for name in ("lwc2", "swc2", "ldc2", "sdc2"):
                classic += [f"{name} ${c},-12(${g})", f"{name} ${c},1023(${g})"]
    reject(
        "mips-unknown-elf",
        ["bc2t 1f\n1:", "bc2fl $cc4,1f\n1:", "mtc2 $2,$3,8", "lwc2 $32,0($3)"],
        ["-march=mips32r6"],
    )
    for endian, triple in [("-EB", "mips-unknown-elf"), ("-EL", "mipsel-unknown-elf")]:
        for cpu in ("mips32r2", "mips32r6"):
            lines = [".set noreorder", *classic, ".p2align 4,0"]
            compare(
                endian + cpu,
                lines,
                triple,
                ["-mabi=32", "-march=" + cpu],
                [mc, "-filetype=obj", "-triple=" + triple, "-mcpu=" + cpu],
            )
        wide = triple.replace("mips", "mips64")
        compare(
            endian + "dmfc2",
            [".set noreorder", "dmfc2 $6,$7", "dmtc2 $20,$31,5", ".p2align 4,0"],
            wide,
            ["-mabi=64", "-march=mips64r2"],
            [mc, "-filetype=obj", "-triple=" + wide, "-mcpu=mips64r2"],
        )
        gnu = shutil.which("mips64-elf-as")
        if gnu:
            lines = [".set noreorder", "1: cfc2 $6,$31", "ctc2 $4,$7", "cop2 0x1ffffff"]
            for branch in ("bc2f", "bc2t", "bc2fl", "bc2tl"):
                lines += [branch + " 1b", "nop", branch + " $cc7,external", "nop"]
            compare(
                endian + "cop2",
                lines + [".p2align 4,0"],
                triple,
                ["-mabi=32", "-march=mips32r2"],
                [gnu, endian, "-32", "-march=mips32r2"],
            )


def reloc(triple, assembler, flags, gnu_flags, kind, pc):
    gnu = shutil.which(assembler)
    if not gnu:
        print(f"{assembler} unavailable, skipping GNU relocation comparison")
        if target == "aarch64":
            sys.exit(77)
        return
    lines = [
        ".data",
        "begin: .long 0x11000001",
        "point: .long 0x12000002",
        ".long 0,0",
        ".globl external",
        ".reloc begin," + kind + ",external+7",
        ".reloc point," + kind + ",point+3",
        ".reloc 8,BFD_RELOC_32,13",
        ".reloc .-4," + pc,
        ".text",
        ".reloc .," + pc,
    ]
    lines += [".data", ".reloc later," + kind + ",external", ".text", "later: .long 0", ".p2align 4,0"]
    if triple.startswith("aarch64"):
        lines += [".data", ".reloc .,R_AARCH64_GLOB_DAT,external+19", ".quad 0x1122334455667788"]
    if "-64" in gnu_flags:
        lines += [".data", ".reloc .,R_MIPS_PC32,external-9", ".long 0x12345678", ".p2align 4,0"]
    if "-32" in gnu_flags:
        for rt, addend in [
            ("HI16", 0x8000),
            ("LO16", 0x12345),
            ("PC16", 12),
            ("26", 8),
            ("SHIFT5", -12),
            ("SHIFT6", 32),
            ("32", -1),
            ("64", 0x87654321),
        ]:
            lines += [".reloc .,R_MIPS_" + rt + ",external+" + str(addend), ".quad 0"]
        lines += [".p2align 4,0"]
    compare("reloc-" + triple, lines, triple, flags, [gnu, *gnu_flags])


if target == "x86_64":
    x86()
    reloc("x86_64-unknown-linux-gnu", "x86_64-linux-gnu-as", [], [], "R_X86_64_32", "R_X86_64_NONE")
elif target == "aarch64":
    reloc("aarch64-none-elf", "aarch64-linux-gnu-as", [], [], "R_AARCH64_ABS32", "R_AARCH64_NONE")
else:
    mips()
    for triple, width, endian in [
        ("mips-unknown-elf", "32", "-EB"),
        ("mipsel-unknown-elf", "32", "-EL"),
        ("mips64-unknown-elf", "64", "-EB"),
    ]:
        reloc(triple, "mips64-elf-as", ["-mabi=" + width], [endian, "-" + width], "R_MIPS_32", "R_MIPS_NONE")
