#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check native register record transport and its debug locations."""
from pathlib import Path
import re
import shutil
import subprocess
import sys


def run(*args):
    subprocess.run(args, check=True)


def body(assembly, name):
    match = re.search(rf"^{name}:\n(.*?)^\.size\s+{name},", assembly, re.M | re.S)
    assert match, f"missing body for {name}"
    return match[1]


def private_pair(assembly):
    name = re.search(r"^(__cross_static_\d+_private_pair):", assembly, re.M)
    assert name, "missing private record producer"
    return body(assembly, name[1])


cc, arch, directory, *extra = sys.argv[1:]
work = Path(directory)
work.mkdir(exist_ok=True, parents=True)
source = Path(__file__).with_suffix(".x")

if arch == "vector-interop":
    compiler, mode = extra
    source = source.with_name("register_vector_record.x")
    obj = work / "vector-record.o"
    exe = work / "vector-record"
    run(cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-O2", f"-f{mode}",
        "-c", source, "-o", obj)
    run(compiler, "-O2", source.with_suffix(".c"), obj, "-o", exe)
    run(exe)
    sys.exit(0)

if arch == "interop":
    compiler, abi, *options = extra
    obj = work / "records.o"
    exe = work / "records"
    run(cc, "-target", "x86_64-unknown-linux-gnu", f"-mabi={abi}", "-O2", *options, "-c", source, "-o", obj)
    flags = ["-DRECORD_WIN64"] if abi == "win64" else []
    run(compiler, "-O2", "-no-pie", "-DRECORD_NATIVE_MAIN", *flags, source.with_suffix(".c"), obj, "-o", exe)
    run(exe)
    sys.exit(0)

cases = {
    "x86_64": [
        ("sysv", ["-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi"],
         ("x_pair", "x_words", "x_floats", "x_mixed", "x_flags", "x_bytes")),
        ("win64", ["-target", "x86_64-unknown-linux-gnu", "-mabi=win64"], ("x_floats", "x_flags")),
        ("cross", ["-target", "x86_64-unknown-linux-gnu", "-mabi=x"], ("x_pair", "x_quad")),
    ],
    "aarch64": [
        ("aapcs64", ["-target", "aarch64-none-elf", "-mabi=aapcs64"],
         ("x_pair", "x_words", "x_floats", "x_mixed", "x_flags", "x_bytes")),
        ("cross", ["-target", "aarch64-none-elf", "-mabi=x"], ("x_pair", "x_quad")),
    ],
    "mips": [
        (f"n64-{endian}", [f"-mprofile={target}-n64", "-mabi=n64"],
         ("x_pair", "x_words", "x_floats", "x_mixed", "x_flags", "x_bytes"))
        for endian, target in (("big", "mips64"), ("little", "mips64el"))
    ] + [
        (f"x64-{endian}", ["-target", f"{target}-unknown-elf", "-march=vr4300", "-mabi=x64"],
         ("x_pair", "x_quad", "x_words", "x_bytes"))
        for endian, target in (("big", "mips"), ("little", "mipsel"))
    ] + [
        (f"cross-{endian}", [f"-mprofile={target}-n64"],
         ("x_pair", "x_quad", "x_words", "x_bytes"))
        for endian, target in (("big", "mips64"), ("little", "mips64el"))
    ],
}
stack_access = {
    "x86_64": r"\(%r(?:sp|bp)\)",
    "aarch64": r"\[sp[\],]|\bsub\s+sp,",
    "mips": r"\(\$(?:sp|fp|29|30)\)",
}[arch]
dump = shutil.which("llvm-dwarfdump")
for abi, flags, functions in cases[arch]:
    assembly = work / f"{abi}.s"
    run(cc, "-O2", "-S", *flags, source, "-o", assembly)
    asm = assembly.read_text()
    for name in functions:
        selected = body(asm, name)
        assert not re.search(stack_access, selected), (abi, name, selected)
    if abi != "win64":
        for name in ("x_send_pair", "x_send_bytes", "x_send_shared", "x_digest_bytes",
                     "x_send_floats", "x_digest_floats"):
            selected = body(asm, name)
            selected = re.sub(r"^\s*(?:str|ldr) x30,.*$", "", selected, flags=re.M)
            selected = re.sub(r"^\s*(?:sd|ld|sw|lw)\s+\$(?:31|ra),.*$", "", selected, flags=re.M)
            assert not re.search(stack_access, selected), (abi, name, selected)
    for name in ("x_volatile", "x_addressed"):
        assert re.search(stack_access, body(asm, name)), (abi, name)
    if arch == "x86_64":
        packed = body(asm, "x_floats")
        unpacked = body(asm, "x_read_floats")
        assert re.search(r"\bv?unpcklps\b", packed), packed
        assert re.search(r"\bv?pshufd\b", unpacked), unpacked
        if abi in ("sysv", "cross"):
            for float_body in (packed, unpacked):
                assert not re.search(r"\bmov[qd]\s+%[er]", float_body), float_body
    if abi != "win64":
        assert not re.search(stack_access, private_pair(asm)), abi
        # The call results in the dispatch and join should never pass
        # through a home. Saves of the link or nonvolatile registers are fine.
        home = {
            "x86_64": r"\bmov\w*\s+%r(?:ax|dx),.*\(%r(?:sp|bp)\)",
            "aarch64": r"\bst(?:r|p)\s+x[01],.*\[sp",
            "mips": r"\bsd\s+\$(?:[23]|v[01]),.*\(\$(?:sp|29)\)",
        }[arch]
        for name in ("x_dispatch", "x_join"):
            selected = body(asm, name)
            assert not re.search(home, selected), (abi, name, selected)
        if arch == "x86_64":
            assert not re.search(stack_access, body(asm, "x_guarded")), abi
        for name in ("x_read_pair", "x_read_last"):
            selected = body(asm, name)
            # A calling function still saves its link register where the
            # instruction set keeps the return address in a register.
            selected = re.sub(r"^\s*(?:str|ldr) x30,.*$", "", selected, flags=re.M)
            selected = re.sub(r"^\s*(?:sd|ld|sw|lw)\s+\$(?:31|ra),.*$", "", selected, flags=re.M)
            assert not re.search(stack_access, selected), (abi, name, selected)
    if dump:
        obj = work / f"{abi}.o"
        run(cc, "-O2", "-g", "-c", *flags, source, "-o", obj)
        run(dump, "--verify", obj)
        info = subprocess.check_output([dump, "--debug-info", obj], text=True)
        locations = re.findall(r'DW_AT_name\s+\("result"\)(.*?)(?=\n0x|\Z)', info, re.S)
        assert any(line.count("DW_OP_piece") >= 2 for loc in locations for line in loc.splitlines()), abi

if arch == "mips":
    # o32 returns the public pair by address. The private interface can
    # still return this pair in the model's register pieces.
    assembly = work / "o32.s"
    run(cc, "-O2", "-S", "-mprofile=vr4300-o32", source, "-o", assembly)
    asm = assembly.read_text()
    assert re.search(stack_access, body(asm, "x_pair"))
    assert not re.search(stack_access, private_pair(asm))

if arch == "x86_64":
    test = source.parents[2]
    source = source.with_name("record_piece_models.x")
    flags = ["-target", "x86_64-unknown-linux-gnu", "-mabi=x", "-DCUSTOM_X86",
             f"--model={test / 'model' / 'abi_dsl.y'}", f"--model={test / 'model' / 'custom.y'}"]
    assembly = work / "custom.s"
    run(cc, "-O2", "-S", *flags, source, "-o", assembly)
    asm = assembly.read_text()
    registers = body(asm, "make_registers")
    assert re.search(r"%(?:e|r)bx\b", registers) and not re.search(stack_access, registers), registers
    stack = body(asm, "make_stack")
    assert re.search(stack_access, stack), stack

# The configured ABI chooses both the register names and the stack path.
source = source.with_name("record_argument_models.x")
model = source.parents[2] / "model" / "record_arguments.y"
custom_options, register = {
    "x86_64": (["-target", "x86_64-unknown-linux-gnu", "-DRECORD_X86"], r"%r10d?\b"),
    "aarch64": (["-target", "aarch64-none-elf", "-DRECORD_ARM"], r"\b[wx]9\b"),
    "mips": (["-mprofile=mips64-n64", "-mabi=n64"], r"\$(?:t2|10|14)\b"),
}[arch]
for mode in ("tree-sra", "no-tree-sra"):
    assembly = work / f"custom-arguments-{mode}.s"
    flags = ["-O2", f"-f{mode}", *custom_options, f"--model={model}"]
    run(cc, "-S", *flags, source, "-o", assembly)
    asm = assembly.read_text()
    regs = body(asm, "register_fields")
    stack = body(asm, "stack_fields")
    assert re.search(register, regs), (arch, mode, regs)
    assert re.search(stack_access, stack), (arch, mode, stack)
    if mode == "tree-sra":
        caller = body(asm, "send_registers")
        caller = re.sub(r"^\s*(?:str|ldr) x30,.*$", "", caller, flags=re.M)
        caller = re.sub(r"^\s*(?:sd|ld|sw|lw)\s+\$(?:31|ra),.*$", "", caller, flags=re.M)
        assert not re.search(stack_access, caller), (arch, mode, caller)
    caller = body(asm, "send_registers")
    if arch == "x86_64":
        assert re.search(r"\bsarq\s+\$40", caller), caller
    elif arch == "aarch64":
        assert re.search(r"\bsbfx .*#0, #24", caller), caller
    if dump:
        obj = assembly.with_suffix(".o")
        run(cc, "-g", "-c", *flags, source, "-o", obj)
        run(dump, "--verify", obj)

if arch == "x86_64":
    source = source.with_name("register_vector_record.x")
    flags = ["-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-O2"]
    for mode in ("tree-sra", "no-tree-sra"):
        assembly = work / f"vector-record-{mode}.s"
        run(cc, "-S", *flags, f"-f{mode}", source, "-o", assembly)
        asm = assembly.read_text()
        for name in ("x_wide_make", "x_wide_take", "x_wide_send", "x_wide_read"):
            selected = body(asm, name)
            assert bool(re.search(stack_access, selected)) == (mode == "no-tree-sra"), (mode, name, selected)
        if dump:
            obj = assembly.with_suffix(".o")
            run(cc, "-g", "-c", *flags, f"-f{mode}", source, "-o", obj)
            run(dump, "--verify", obj)
