# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""What a naked function writes to a bound register stays there until it leaves."""
from pathlib import Path
import shutil
import subprocess
import sys

cc, ld, arch = sys.argv[1:]
manual = Path(__file__).resolve().parents[3] / "doc/language.md"
program = manual.read_text().split("## Program entry\n")[1].split("```x\n")[1].split("```")[0]
pointer, held, free, leave = {
    "x86_64": ("rdi", ["r9", "r10", "r11"], ["r8", "rax", "rcx", "flags"], "$::_ret();"),
    "aarch64": ("x0", ["x9", "x10", "x11"], ["x12", "x13", "x14", "nzcv"], "$::_ret();"),
    "arm": ("r0", ["r1", "r2", "r3"], ["r4", "r5", "r6"], 'register label link "r14"; goto link;'),
    "mips": ("a0", ["t0", "t1", "t2"], ["t3", "t4", "t5"], 'register label link "ra"; goto link;'),
    "powerpc": ("r3", ["r5", "r6", "r7"], ["r8", "r9", "r10", "cr0", "ca"], "$::_blr();"),
    "riscv": ("a0", ["a1", "a2", "a3"], ["a4", "a5", "a6", "x6"], "$::_ret();"),
}[arch]
targets = {
    "x86_64": ["x86_64"], "aarch64": ["aarch64"], "arm": ["armv7"], "powerpc": ["powerpc"],
    "mips": ["mips", "mipsel", "mips64", "mips64el"], "riscv": ["riscv32", "riscv64"],
}[arch]
floating = floats_hold = ""
if arch == "x86_64":
    # The first vector registers serve ordinary functions as temporaries.
    floating = """
[[naked, clobber("xmm0", "xmm1", "xmm7", "xmm13", "flags", "memory")]] global void floats(f64 *from "rdx") {
    register f64 a "xmm0", c "xmm1";
    a = from[0];
    c = from[2];
    from[1] = c * from[2];
    if (c == from[1]) c = c + a;
    from[3] = a - c;
    $::_ret();
}
"""
    floats_hold = "f64 real[4] = { 1.5, 0.0, 4.0 }; floats(real); if (real[1] != 16.0 || real[3] != -2.5) exit(6);"
names = ", ".join(f'"{name}"' for name in [*held, *free, "memory"])
bound = ", ".join(f'{name} "{reg}"' for name, reg in zip("abc", held))
Path("registers.x").write_text(program.split('[[abi("linux-start")')[0] + f"""
// Three registers are set first. Everything that follows needs others.
[[naked, clobber("memory", "{free[0]}")]] global void store(uptr *to "{pointer}") {{
    register uptr {bound};
    to[4] = a;
    to[5] = b;
    to[6] = c;
    {leave}
}}
[[naked, clobber({names})]] global void jump(uptr *from "{pointer}") {{
    register uptr {bound};
    a = from[0];
    b = from[1];
    c = from[2];
    from[3] = (from[0] ^ 0x12345678) + 5;
    goto store;
}}
[[naked, clobber({names})]] global void leave(uptr *from "{pointer}") {{
    register uptr {bound};
    a = from[0];
    b = from[1];
    if (from[2]) c = from[2];
    else c = 9;
    from[3] = (from[1] ^ 0x12345678) + 5;
    {leave}
}}
// The registers of an ended lifetime are free again.
[[naked, clobber({names})]] global void reuse(uptr *from "{pointer}") {{
    {{
        register uptr {bound};
        a = from[0];
        b = from[1];
        c = from[2];
        from[4] = a + b + c;
        from[6] = a - from[1];
    }}
    from[5] = (from[0] ^ from[1]) + (from[1] ^ from[2]) + ((from[2] ^ 0x12345678) << 1);
    {leave}
}}
[[naked, clobber({names})]] global void both(uptr *from "{pointer}") {{
    register label back "{free[0]}" = both::resume;
    from[7] = (uptr)back;
    goto jump;
resume:
    {leave}
}}
{floating}static uptr words[8] = {{ 11, 22, 33 }};
[[abi("linux-start"), noreturn, link_name("_start")]]
global void start() {{
    jump(words);
    if (words[3] != (11 ^ 0x12345678) + 5) exit(1);
    for (u32 i = 0; i < 3; ++i) if (words[4 + i] != words[i]) exit(2);
    leave(words);
    if (words[3] != (22 ^ 0x12345678) + 5) exit(3);
    reuse(words);
    if (words[4] != 66 || words[5] != (11 ^ 22) + (22 ^ 33) + ((33 ^ 0x12345678) << 1)) exit(4);
    if (words[6] != (uptr)11 - 22) exit(5);
    {floats_hold}
    exit(0);
}}
""")

missing = []
for machine in targets:
    flags = ["-target", machine + ("-unknown-linux-gnueabihf" if arch == "arm" else "-unknown-linux-gnu")]
    if arch == "mips":
        flags += (["-mabi=n64", "-march=mips64r2", "-mcmodel=large"] if "64" in machine
                  else ["-mabi=o32", "-march=mips32r2"])
    emulator = "qemu-" + {"powerpc": "ppc", "armv7": "arm"}.get(machine, machine)
    qemu = shutil.which(emulator) or shutil.which(emulator + "-static")
    if not qemu:
        missing.append(emulator)
    for level in ("-O0", "-O2", "-Os"):
        image = f"./{machine}{level}"
        # RISC-V's far jump writes t1, which its machine code does not say.
        check = [] if arch == "riscv" else ["-fcheck-machine-writes"]
        subprocess.run([cc, *flags, level, "-fno-eval-calls", *check, "-c", "registers.x", "-o", image + ".o"],
                       check=True, timeout=60)
        subprocess.run([ld, "-static", "-e", "_start", image + ".o", "-o", image], check=True, timeout=60)
        if qemu:
            result = subprocess.run([qemu, image], timeout=20).returncode
            assert result == 0, (image, result)
if arch == "x86_64":
    # A division needs rax and rdx. They must be in the contract and hold
    # no bound object.
    for held, free, reason in (("rax", "rdx", "register 'rax', which holds a bound object"),
                               ("r9", "rax", "register 'rdx' outside the naked function's clobber contract")):
        Path("division.x").write_text(f"""
[[naked, clobber("{held}", "{free}", "r10", "r11", "flags", "memory")]] global void divide(uptr *from "rdi") {{
    register uptr a "{held}", b "r10";
    a = from[0];
    b = from[1] / (from[2] | 1);
    $::_ret();
}}
""")
        result = subprocess.run([cc, "-target", "x86_64-unknown-linux-gnu", "-O2", "-S", "division.x", "-o", "division.s"],
                                capture_output=True, text=True)
        assert result.returncode == 1 and reason in result.stderr, result.stderr

if missing:
    print("Missing", *missing)
    sys.exit(77)
