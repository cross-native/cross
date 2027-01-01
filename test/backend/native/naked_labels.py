# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A naked function keeps the code of each label whose address leaves it."""
from pathlib import Path
import re
import subprocess
import sys

cc, arch = sys.argv[1:]
target, register, clobbers, link, marker = {
    "x86_64": ("x86_64-linux-gnu", "rax", ["rax"], "", "nop"),
    "aarch64": ("aarch64-linux-gnu", "x30", ["x30", "x9", "x10", "x16", "x17"], "", "eret"),
    "arm": ("armv7-linux-gnueabihf", "r14", ["r0", "r1", "r2", "r3", "r12"], "", "wfi"),
    "mips": ("mips-linux-gnu", "ra", ["ra", "at", "t0", "t1"], "", "syscall"),
    "powerpc": ("powerpc-linux-gnu", "r12", ["r12", "r11", "r0", "r9", "lr"], "$::_mtlr(link);", "rfi"),
    "riscv": ("riscv64-unknown-elf", "x1", ["x5", "x6", "x7"], "", "fence_i"),
}[arch]
names = ", ".join(f'"{name}"' for name in [*clobbers, "memory"])
head = f"[[naked, clobber({names})]] global void"
resume = f"goto work; resume: $::_{marker}(); goto resume;"
for kind, view in (("label", ""), ("uptr", "(uptr)")):
    Path("labels.x").write_text(f"""
[[noinline]] static void work() {{}}
static {kind} next;
global {kind} table[1] = {{ {view}in_data::resume }};
{head} in_register() {{
    {{ register {kind} link "{register}"; link = {view}in_register::resume; {link} }}
    {resume}
}}
{head} in_memory() {{
    {{ register {kind} link "{register}"; link = {view}in_memory::resume; next = link; }}
    {resume}
}}
{head} in_data() {{ {resume} }}
""")
    for level in ("-O0", "-O2", "-Os"):
        text = subprocess.check_output([cc, "-target", target, level, "-w", "-S", "labels.x", "-o", "-"], text=True)
        found = len(re.findall(rf"^\s+{marker.replace('_', '.')}\b", text, re.M))
        assert found == 3, (kind, level, found, text)
