# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Discover the same outside uses through either ELF assembler."""
import shutil
import subprocess
import sys
from pathlib import Path

arch, mode, cc, assembler, ld, clang, directory = sys.argv[1:]
root = Path(directory)
root.mkdir(parents=True, exist_ok=True)
mips = arch == "mips"
target = {"mips": "mips-unknown-elf", "aarch64": "aarch64-none-elf", "x86_64": "x86_64-unknown-linux-gnu"}[arch]
cross_flags = ["-target", target, "-march=vr4300"] if mips else ["-target", target]
gnu_as = shutil.which({"mips": "mips64-elf-as", "aarch64": "aarch64-linux-gnu-as", "x86_64": "x86_64-linux-gnu-as"}[arch])
ar = shutil.which("llvm-ar") or shutil.which("ar")
clang = clang if Path(clang).is_file() else shutil.which("clang")
if not ar or not clang or (mode == "gnu" and not gnu_as):
    sys.exit(77)


def run(*args):
    subprocess.run(args, cwd=root, check=True)


def assemble(source, output):
    if mode == "gnu":
        flags = ["-EB", "-march=vr4300", "-mabi=32"] if mips else []
        run(gnu_as, *flags, source, "-o", output)
    else:
        run(assembler, *cross_flags, source, "-o", output)


def compile_cross(source, output):
    run(cc, *cross_flags, "-fmark-cross-object", "-S", source, "-o", output + ".s")
    assemble(output + ".s", output)


exports = {
    "api_c", "api_archive", "api_asm", "api_assignment", "api_defined",
    "api_entry", "api_extern", "api_forced", "api_image", "api_provide",
    "api_fallback", "api_weak_override",
}
private = {"api_unused", "api_unloaded"}
(root / "definitions.x").write_text("".join(
    f"global u32 {name} = {value}u32;\n"
    for value, name in enumerate(sorted((exports - {"api_entry"}) | private), 1)
) + "global u32 api_entry() { return 0u32; }\n"
    "global u32 api_cross_only() { return 23u32; }\n")
(root / "same-language.x").write_text(
    "global u32 api_cross_only();\n"
    "global u32 cross_reader() { return api_cross_only(); }\n"
)
compile_cross("definitions.x", "definitions.o")
# Exercise cc's direct object output alongside both external assembly paths.
run(cc, *cross_flags, "-fmark-cross-object", "-c", "same-language.x", "-o", "same-language.o")

(root / "outside.c").write_text(
    "extern unsigned api_c;\n"
    "unsigned *c_ref = &api_c;\n"
)
c_flags = ["-march=mips3", "-mabi=o32", "-mno-abicalls", "-G0"] if mips else []
run(clang, "--target=" + target, *c_flags, "-fno-pic", "-c", "outside.c", "-o", "outside.o")

for name, text in (
    ("assembly", ".data\n.long api_asm\n.weak api_weak_override\n"
                 "api_weak_override: .long api_weak_override\n"),
    ("live_member", ".data\n.globl archive_slot\narchive_slot: .long api_archive\n"),
    ("unused_member", ".data\n.globl unused_slot\nunused_slot: .long api_unloaded\n"),
    ("foreign", ".text\n.globl foreign_entry\nforeign_entry: .long 0\n"),
):
    (root / (name + ".s")).write_text(text)
    assemble(name + ".s", name + ".o")
run(ar, "rcs", "members.a", "live_member.o", "unused_member.o")
run(ld, "-e", "foreign_entry", "-u", "api_image", "foreign.o", "-o", "foreign.elf")

(root / "layout.ld").write_text(
    "ENTRY(api_entry)\n"
    "EXTERN(api_extern archive_slot)\n"
    "SECTIONS {\n"
    "  .text 0x10000 : { *(.text*) }\n"
    "  .data : { *(.data* .sdata*) alias = api_assignment; }\n"
    "  ASSERT(DEFINED(api_defined), \"api_defined is required\")\n"
    "}\n"
    "PROVIDE(api_provide = api_fallback);\n"
)
inputs = ("-T", "layout.ld", "-u", "api_forced", "--just-symbols=foreign.elf",
          "definitions.o", "same-language.o", "outside.o", "assembly.o", "members.a")
run(ld, *inputs, "-o", "ordinary.elf")
run(ld, *inputs, "--print-export-list=exports.txt", "-o", "trial.elf")
actual = (root / "exports.txt").read_text()
assert actual == "".join(name + "\n" for name in sorted(exports)), actual
assert (root / "ordinary.elf").read_bytes() == (root / "trial.elf").read_bytes()

run(cc, *cross_flags, "-fwhole-program", "-fwhole-program-exports=exports.txt", "-c",
    "definitions.x", "same-language.x", "-o", "group.o")
run(ld, *(name for name in inputs if name not in {"definitions.o", "same-language.o"}),
    "group.o", "-o", "whole.elf")
