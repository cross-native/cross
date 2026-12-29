# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise fixed-size compiler pools and run both units after linking."""
from pathlib import Path
import platform
import re
import shutil
import struct
import subprocess
import sys

cc, assembler, cross_ld, arch, output = sys.argv[1:]
work = Path(output).resolve()
work.mkdir(parents=True, exist_ok=True)
here = Path(__file__).resolve().parent
root = here.parents[2]
source = here / "merge_constants.x"
aarch64 = root / "test/target/aarch64/codegen"
mips = root / "benchmark/mips32"
merge, alloc = 0x10, 0x2


def run(*args):
    return subprocess.check_output(args, cwd=work, timeout=60)


def require(tool):
    if not shutil.which(tool):
        print(f"skipping {arch}: {tool} unavailable")
        sys.exit(77)


def elf_sections(path):
    data = path.read_bytes()
    wide = data[4] == 2
    endian = "<" if data[5] == 1 else ">"
    offset = struct.unpack_from(endian + ("Q" if wide else "I"), data, 40 if wide else 32)[0]
    stride, count, names = struct.unpack_from(endian + "3H", data, 58 if wide else 46)
    headers = [struct.unpack_from(endian + ("II4QII2Q" if wide else "10I"), data, offset + i * stride)
               for i in range(count)]
    strings = data[headers[names][4]:headers[names][4] + headers[names][5]]
    return {strings[name:strings.index(0, name)].decode(): (flags, alignment, size, data[start:start + length])
            for name, _, flags, _, start, length, _, _, alignment, size in headers}


if arch == "x86_64":
    if platform.system() != "Linux" or platform.machine() not in ("x86_64", "amd64"):
        sys.exit(77)
    require("ld.bfd")
    flags = ["-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi"]
    # An AVX-free target loads the 32-byte entry with two 16-byte loads.
    # Keep the 32-byte literal whole even on an SSE2 target whose
    # return convention allows two independent 16-byte pieces.
    level = ["-Oz", "-DVECTOR_BYTES=32", "-fno-tree-sra"]
    widths = {4, 8, 16, 32}
    startup = work / "start.s"
    startup.write_text(""".text
.globl _start
_start:
    call test_main
    movl %eax, %edi
    movl $60, %eax
    syscall
.section .note.GNU-stack,"",@progbits
""")
    # Keep the four input-pool names visible in the executable section table.
    script = """ENTRY(_start)
SECTIONS
{
    . = 0x400000;
    .text : { *(.text .text.*) }
    .rodata : { *(.rodata .rodata.*) }
    .data : { *(.data .data.*) }
    .bss : { *(.bss .bss.*) }
}
"""
    linkers = ["ld.bfd", cross_ld]
elif arch == "aarch64":
    require("qemu-system-aarch64")
    flags = ["-target", "aarch64-none-elf"]
    level = ["-O2", "-DVECTOR_BYTES=16"]
    widths = {16}
    startup = aarch64 / "start.s"
    script = (aarch64 / "bare.ld").read_text()
    linkers = [cross_ld, "aarch64-linux-gnu-ld"]
else:
    require("qemu-system-mips64")
    require("llvm-objcopy")
    flags = ["-mprofile=vr4300-o32"]
    level = ["-Oz", "-Dtest_main=benchmark_main"]
    widths = {8}
    startup = mips / "startup.s"
    script = (mips / "bare.ld").read_text()
    linkers = [cross_ld, "mips64-elf-ld"]
linkers = [ld for ld in linkers if shutil.which(ld)]

pool_sections = {f".rodata.cst{width}": width for width in sorted(widths)}
layout = "".join(f"    {name} : {{ *({name}) }}\n" for name in pool_sections)
(work / "layout.ld").write_text(script.replace("    .rodata :", layout + "    .rodata :"))
run(assembler, *flags, startup, "-o", "start.o")

defines = [f"-Dpool_{name}=pool_{name}_other" for name in
           ("named", "single", "double", "vector", "wide", "check")]
for enabled in (False, True):
    option = "-fmerge-constants" if enabled else "-fno-merge-constants"
    for i, symbol_flags in enumerate((["-DCALL_OTHER=1"], defines)):
        run(cc, *flags, *level, option, *symbol_flags, "-ffunction-sections", "-fdata-sections",
            "-c", source, "-o", f"unit{i}.o")
    units = [elf_sections(work / f"unit{i}.o") for i in range(2)]
    payload = {}
    input_bytes = {}
    for sections in units:
        declared = [header for name, header in sections.items() if name.startswith(".rodata.pool_named")]
        assert len(declared) == 1 and declared[0][0] == alloc
        existing = {name for name in sections if name.startswith(".rodata.cst")}
        assert existing == (set(pool_sections) if enabled else set()), existing
    for name, width in pool_sections.items():
        if not enabled:
            continue
        pieces = []
        for sections in units:
            flags_value, alignment, entry_size, data = sections[name]
            assert (flags_value, alignment, entry_size) == (alloc | merge, width, width), name
            assert len(data) % width == 0
            pieces.extend(data[i:i + width] for i in range(0, len(data), width))
        payload[name] = set(pieces)
        input_bytes[name] = width * len(pieces)
        assert len(payload[name]) < len(pieces), name
    for ld in linkers:
        run(ld, "-T", "layout.ld", "start.o", "unit0.o", "unit1.o", "-o", "program")
        sections = elf_sections(work / "program")
        for name, entries in payload.items():
            width = pool_sections[name]
            data = sections[name][3]
            actual = [data[i:i + width] for i in range(0, len(data), width)]
            assert sorted(actual) == sorted(entries), (ld, name, len(actual), len(entries))
        if arch == "x86_64":
            run(work / "program")
        elif arch == "aarch64":
            run("qemu-system-aarch64", "-M", "virt", "-cpu", "cortex-a57", "-nographic",
                "-semihosting", "-kernel", "program")
        else:
            run("llvm-objcopy", "-O", "binary", "program", "program.bin")
            (work / "wrapper.s").write_text((mips / "wrapper.s.in").read_text().replace("@IMAGE@", "program.bin"))
            run(assembler, "-target", "mips64-unknown-elf", "-march=vr4300", "-mabi=n64",
                "wrapper.s", "-o", "wrapper.o")
            run(cross_ld, "-T", mips / "wrapper.ld", "wrapper.o", "-o", "wrapper")
            run("qemu-system-mips64", "-M", "malta", "-cpu", "R4000", "-m", "64M", "-bios", "none",
                "-kernel", "wrapper", "-display", "none", "-serial", "none", "-serial", "none",
                "-serial", "stdio", "-monitor", "none", "-no-reboot", "-semihosting")
        sizes = " ".join(f"{name} {input_bytes[name]}->{len(sections[name][3])}"
                         for name in payload)
        print(f"{arch}: {ld} {option} passed {sizes}", flush=True)

check_names = rb'^\.section "\.rodata\.cst(\d+)","aM",@progbits,\1$'
if arch == "x86_64":
    for options in ([], ["-ffunction-sections"], ["-fdata-sections"], ["-ffunction-sections", "-fdata-sections"]):
        asm = run(cc, *flags, *level, *options, "-S", source, "-o", "-")
        assert {int(size) for size in re.findall(check_names, asm, re.M)} == widths
        assert re.search(rb'^pool_named:\n', asm, re.M)
    asm = run(cc, *flags, "-Oz", "-fno-tree-sra", "-DVECTOR_BYTES=64", "-ffunction-sections", "-S", source, "-o", "-")
    assert b'.section ".rodata.pool_extra","a",@progbits\n.p2align 6\n' in asm
    assert b'.rodata.cst64' not in asm
    for target in ("x86_64-pc-windows-msvc", "x86_64-apple-darwin"):
        common = ["-target", target, "-Oz", "-DVECTOR_BYTES=16", "-S", source, "-o", "-"]
        assert run(cc, "-fmerge-constants", *common) == run(cc, "-fno-merge-constants", *common)
if arch == "mips":
    model = work / "literal-base.xm"
    model.write_text("""data_base "pool-base" {
    base = "gp";
    sections = [".sdata", ".sbss"];
    max_size = 8;
    kinds = ["literal"];
    external = true;
}
""")
    asm = run(cc, *flags, *level, f"--model={model}", "-mdata-bases=pool-base", "-S", source, "-o", "-")
    assert b'.section ".sdata",' in asm and b"%gp_rel(" in asm
    assert not re.search(check_names, asm, re.M)
