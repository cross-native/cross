# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Only a complete, writable stack argument is a parameter home."""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

cc, source, arch = sys.argv[1:]
flags, frame, store = {
    "x86_64": (["-target", "x86_64-unknown-linux-gnu"], r"subq.*%rsp|pushq", r"mov\w+\s+%\w+, .*\(%rsp\)"),
    "aarch64": (["-target", "aarch64-none-elf"], r"sub sp,|\[sp, #-", r"st\w+ .*\[sp"),
    "mips": (["-target", "mips-unknown-elf", "-march=vr4300"], r"addiu\s+\$sp,\$sp,-", r"s[dw]\s+.*\(\$sp\)"),
    "powerpc": (["-target", "powerpc-unknown-linux-gnu"], r"addi %r1,%r1,-", r"stw .*\(%r1\)"),
}[arch]


def compile_with(*options):
    return subprocess.check_output([cc, *flags, "-O2", *options, "-S", source, "-o", "-"], text=True)


def body(text, name):
    return re.search(rf"^{name}:\n(.*?)^\.(?:end|size) {name}\b", text, re.M | re.S)[1]


text = compile_with("-mabi=x")
assert not re.search(frame, body(text, "element")), body(text, "element")
# Spilling the result pointer is fine. Copying the whole record is not.
assert len(re.findall(store, body(text, "identity"))) <= 2, body(text, "identity")
if arch == "aarch64":
    assert body(text, "narrow").count("ldp x") == 2, body(text, "narrow")
    assert body(text, "identity").count("ldp q") == 3, body(text, "identity")
    assert body(text, "identity").count("stp q") == 3, body(text, "identity")
assert re.search(frame, body(compile_with("-mabi=x", "-fno-tree-sra"), "element"))
with tempfile.TemporaryDirectory() as directory:
    model = Path(directory) / "borrow.xm"
    architecture = "x86-64" if arch == "x86_64" else arch
    bits = 32 if arch in ("mips", "powerpc") else 64
    model.write_text(f'abi "borrow" {{ architecture = "{architecture}"; address_bits = {bits}; inherits = "x"; '
                     'writable_stack_arguments = false; }\n')
    borrowed = compile_with(f"--model={model}", "-mabi=borrow")
    assert re.search(frame, body(borrowed, "element")), body(borrowed, "element")
