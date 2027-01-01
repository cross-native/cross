# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run bare-metal exception handlers and compare the interrupted register files."""
from pathlib import Path
import shutil
import subprocess
import sys

cc, clang, arch = sys.argv[1:]


def run(*args, fail=False):
    p = subprocess.run(args, capture_output=True, text=True, timeout=15)
    assert bool(p.returncode) == fail, (args, p.returncode, p.stderr)
    return p.stderr if fail else p.stdout


def compile_entry(flags, name, body):
    Path("entry.x").write_text(f"""
global volatile u32 hits;
global volatile f32 sum;
[[noinline]] global f32 work(f32 x) {{ return x + 1.0f32; }}
[[interrupt("{name}")]] global void handler() {{
    {body}
    hits += 1u32;
}}
""")
    options = [*flags, "-O2", "-fno-omit-frame-pointer", "-g", "-fcheck-machine-writes"]
    run(cc, *options, "-S", "entry.x", "-o", "entry.s")
    run(cc, *options, "-c", "entry.x", "-o", "entry.o")
    return Path("entry.s").read_text()


def external_call(flags, name, expected):
    # Without a local body there is no private register summary. Use
    # the full call contract, even for a final call under size tuning.
    Path("external.x").write_text(f"""
global f32 send(f32 value);
[[interrupt("{name}")]] global void tick() {{ send(3.0f32); }}
""")
    for level in ("-O0", "-Os"):
        options = [*flags, level, "-g", "-fcheck-machine-writes"]
        run(cc, *options, "-S", "external.x", "-o", "external.s")
        text = Path("external.s").read_text()
        assert all(word in text for word in expected), text
        run(cc, *options, "-c", "external.x", "-o", "external.o")


bodies = ["", "sum = work(sum); if (sum != (f32)(hits + 1u32)) hits += 128u32;", """
    [[aligned(128)]] stack volatile u32 x;
    x = hits;
    if (((uptr)&x & 127) || x != hits) hits += 128u32;
""", """
    [[aligned(64)]] stack volatile u8 buf[12288];
    buf[0] = 1u8;
    buf[12287] = 3u8;
    if (((uptr)&buf[0] & 63) || buf[0] + buf[12287] != 4) hits += 128u32;
"""]
# Cross the signed 16-bit displacement limit to exercise far frame addresses.
bodies.append(bodies[-1].replace("12288", "65536").replace("12287", "65535"))


def aarch64_start():
    # Two 800-byte snapshots on the interrupted stack, including NZCV and all Qs.
    def snapshot(off):
        lines = [f"str x{i},[sp,#{off + i*8}]" for i in range(31)]
        lines += [f"str q{i},[sp,#{off + 256 + i*16}]" for i in range(32)]
        for i, reg in enumerate(("nzcv", "fpcr", "fpsr")):
            lines += [f"mrs x0,{reg}", f"str x0,[sp,#{off+768+i*8}]"]
        return "\n".join(lines)
    return """
.text
.global _start
_start:
    ldr x0,=0x40200000
    mov sp,x0
    mov x0,#0x300000
    msr cpacr_el1,x0
    adr x0,vectors
    msr vbar_el1,x0
    isb
    sub sp,sp,#1600
    str xzr,[sp,#248]
    str xzr,[sp,#1048]
again:
    mov x0,#0x60000000
    msr nzcv,x0
    mov x0,#0x400000
    msr fpcr,x0
    mov x0,#1
    msr fpsr,x0
""" + "\n".join(f"    movi v{i}.16b,#{i+1}" for i in range(32)) + "\n" + \
        "\n".join(f"    mov x{i},#{i+50}" for i in range(31)) + "\n" + snapshot(0) + """
    mov x0,#50
    svc #1
""" + snapshot(800) + """
    mov x0,sp
    add x1,x0,#800
    mov x2,#99
1:  ldr x3,[x0],#8
    ldr x4,[x1],#8
    cmp x3,x4
    b.ne fail
    subs x2,x2,#1
    b.ne 1b
    ldr x0,=hits
    ldr w0,[x0]
    cmp w0,#32
    b.lo again
    b.ne fail
    mov x2,#0
    b exit
fail:
    mov x2,#1
exit:
    mov x0,#0x18
    ldr x3,=0x20026
    stp x3,x2,[sp]
    mov x1,sp
    hlt #0xf000
.balign 2048
vectors:
    .space 512
    b handler
"""


def arm_start():
    def snapshot(off):
        lines = ["    stmia sp,{r0-r12,lr}" if off == 0 else "    stmdb sp!,{r0-r12,lr}",
                 "    mrs r0,cpsr", "    str r0,[sp,#56]", "    vmrs r0,fpscr", "    str r0,[sp,#60]"]
        lines += [f"    vstr d{i},[sp,#{64+i*8}]" for i in range(32)]
        return "\n".join(lines)
    return """
.syntax unified
.arm
.fpu neon
.text
.global _start
_start:
    cps #19
    ldr sp,=0x40200004
    cps #31
    ldr sp,=0x40100000
    adr r0,vectors
    mcr p15,0,r0,c12,c0,0
    mov r0,#0xf00000
    mcr p15,0,r0,c1,c0,2
    isb
    mov r0,#0x40000000
    vmsr fpexc,r0
    sub sp,sp,#320
again:
    mov r0,#0x400000
    vmsr fpscr,r0
    cmp r0,r0
""" + "\n".join(f"    vmov.i8 d{i},#{i+1}" for i in range(32)) + "\n" + \
        "\n".join(f"    mov r{i},#{i+50}" for i in [*range(13), 14]) + "\n" + snapshot(0) + """
    mov r0,#50
    sub sp,sp,#264
    svc #1
""" + snapshot(320) + """
    mov r0,sp
    add r1,r0,#320
    mov r2,#80
1:  ldr r3,[r0],#4
    ldr r4,[r1],#4
    cmp r3,r4
    bne fail
    subs r2,r2,#1
    bne 1b
    add sp,sp,#320
    ldr r0,=hits
    ldr r0,[r0]
    cmp r0,#32
    blo again
    bne fail
    mov r2,#0
    b exit
fail:
    mov r2,#1
exit:
    mov r0,#0x20
    ldr r3,=0x20026
    str r3,[sp]
    str r2,[sp,#4]
    mov r1,sp
    svc #0x123456
.balign 32
vectors:
    b fail
    b fail
    ldr pc,=handler
    b fail
    b fail
"""


def arm_family():
    arm = arch == "arm"
    flags = ["-mprofile=armv7-eabi", "-mneon"] if arm else ["-mprofile=aarch64-elf"]
    cpu = "cortex-a15" if arm else "cortex-a57"
    triple = "armv7-none-eabi" if arm else "aarch64-none-elf"
    external_call(flags, "irq", ("vstm", "vmrs", "ldmdb") if arm else ("fpcr", "fpsr", "eret"))
    Path("start.s").write_text(arm_start() if arm else aarch64_start())
    run(clang, "-target", triple, "-c", "start.s", "-o", "start.o")
    for mode in ([[], ["-mthumb"]] if arm else [[]]):
        for name in (["irq", "fiq", "svc", "undef", "abort", "data_abort"] if arm else ["irq", "irq_nested"]):
            text = compile_entry(flags + mode, name, "")
            assert ("eret" in text if not arm else "pc" in text), text
        for body in bodies:
            text = compile_entry(flags + mode, "svc" if arm else "irq_nested", body)
            run("ld.lld", "--image-base=0x40000000", "-Ttext=0x40010000", "start.o", "entry.o", "-o", "image")
            run(emulator, "-M", "virt", "-cpu", cpu, "-nographic", "-semihosting", "-kernel", "image")
    if arm:
        Path("soft.x").write_text('global void send(); [[interrupt("irq")]] global void tick() { send(); }')
        run(cc, "-mprofile=gba", "-marm", "-O2", "-S", "soft.x", "-o", "soft.s")
        text = Path("soft.s").read_text()
        assert "bl" in text and "vmrs" not in text and "vstm" not in text
        text = compile_entry(["-mprofile=thumbv6m-eabi"], "irq", "")
        assert "bx" in text or "pop" in text



def monitor(*args):
    # The guest parks after publishing a result in RAM. Allow slow hosts
    # several attempts, and keep the register dump for failures.
    import time
    with open("monitor.log", "w+") as log:
        p = subprocess.Popen([*args, "-display", "none", "-monitor", "stdio", "-serial", "none"],
                             stdin=subprocess.PIPE, stdout=log, stderr=log, text=True)
        try:
            for _ in range(50):
                time.sleep(0.1)
                if p.poll() is not None:
                    break
                p.stdin.write("xp /1wx 0x600000\n")
                p.stdin.flush()
                output = Path("monitor.log").read_text()
                if "0x00001234" in output:
                    return
                if "0x0000dead" in output:
                    break
            if p.poll() is None:
                p.stdin.write("info registers\n")
                p.stdin.flush()
                time.sleep(0.1)
            raise AssertionError(Path("monitor.log").read_text()[-1800:])
        finally:
            if p.poll() is None:
                p.communicate("quit\n", timeout=5)


def powerpc():
    external_call(["-mprofile=powerpc-eabi"], "irq", ("mfxer", "mfctr", "mfcr", "mffs", "rfi"))

    def snapshot(off):
        rows = [f"stmw 0,{off}(1)"]
        rows += [f"stfd {i},{off+128+8*i}(1)" for i in range(32)]
        for i, op in enumerate(("mfcr", "mflr", "mfctr", "mfxer", "mfmsr")):
            rows += [f"{op} 0", f"stw 0,{off+384+i*4}(1)"]
        rows += ["mffs 0", f"stfd 0,{off+408}(1)"]
        return "\n".join(rows)
    Path("start.s").write_text("""
.section .vector,"ax"
    mtspr 272,0
    li 0,8192
    mtmsr 0
    isync
    mfspr 0,272
    b handler
.text
.global _start
_start:
    li 0,8192
    mtmsr 0
    isync
    lis 1,0x80
    addi 1,1,8
again:
    lis 0,0x2000
    mtxer 0
    li 0,123
    mtctr 0
    mtlr 0
    mtcr 0
    lis 0,0x4010
    stw 0,-8(1)
""" + "\n".join(f"    li 0,{100+i}\n    stw 0,-4(1)\n    lfd {i},-8(1)" for i in range(32)) + "\n" +
                               "\n".join(f"    li {i},{i+30}" for i in range(32) if i != 1) + "\n" + snapshot(0) + """
    lfd 0,128(1)
    li 0,30
    sc
""" + snapshot(416) + """
    mr 3,1
    li 4,104
    mtctr 4
loop:
    lwz 5,0(3)
    lwz 6,416(3)
    cmpw 5,6
    bne fail
    addi 3,3,4
    bdnz loop
    lis 4,hits@ha
    lwz 4,hits@l(4)
    cmpwi 4,32
    blt again
    bne fail
    li 0,0x1234
    b done
fail:
    li 0,0
    ori 0,0,0xdead
done:
    lis 4,0x60
    stw 0,0(4)
    b .
""")
    Path("image.ld").write_text("""ENTRY(_start)
SECTIONS {
 .vector 0xc00 : { *(.vector) }
 .text 0x100000 : { *(.text*) }
 .rodata : { *(.rodata*) }
 .data : { *(.data*) *(.sdata*) }
 .bss : { *(.bss*) *(.sbss*) *(COMMON) }
 /DISCARD/ : { *(.eh_frame) }
}""")
    run(clang, "-target", "powerpc-none-elf", "-c", "start.s", "-o", "start.o")
    for body in bodies:
        text = compile_entry(["-mprofile=powerpc-eabi"], "irq_nested", body)
        assert "rfi" in text and "mfsrr0" in text
        run("ld.lld", "-T", "image.ld", "start.o", "entry.o", "-o", "image")
        monitor(emulator, "-M", "g3beige", "-cpu", "750", "-device", "loader,file=image,cpu-num=0")
    text = compile_entry(["-mprofile=gamecube"], "irq", bodies[1])
    assert "psq_st" in text and "psq_l" in text and "912" in text and "mfsrr0" not in text


def mips_start(wide):
    step = 8 if wide else 4
    size = step * 68
    store = "sd" if wide else "sw"
    load = "ld" if wide else "lw"
    prefix = "d" if wide else ""
    seed = (1 << 40) if wide else 0
    regs = [i for i in range(1, 32) if i not in (26, 27, 29)]
    def snapshot(off):
        rows = [f"{store} ${i},{off+step*i}($sp)" for i in regs]
        rows += [f"{store}c1 $f{i},{off+step*(32+i)}($sp)" for i in range(32)]
        for i, op in enumerate(("mfhi $26", "mflo $26", "cfc1 $26,$31", "mfc0 $26,$12")):
            rows += [op, f"{store} $26,{off+step*(64+i)}($sp)"]
        return "\n".join(rows)
    vector_copy = "\n".join(f"lw $2,{i}($27)\nsw $2,{384+i}($26)" for i in range(0, 20, 4))
    fprs = "\n".join(f"{prefix}li $26,{seed+i+100}\n{prefix}mtc1 $26,$f{i}" for i in range(32))
    gprs = "\n".join(f"{prefix}li ${i},{seed+i+20}" for i in regs)
    return f"""
.set noreorder
.set noat
.text
vector:
    {prefix}mfc0 $26,$14
    {prefix}addiu $26,$26,4
    {prefix}mtc0 $26,$14
    j handler
    nop
.section .text.boot,"ax"
.globl _start
_start:
    lui $26,0x8000
    lui $27,%hi(vector)
    addiu $27,$27,%lo(vector)
{vector_copy}
    lui $29,0x8080
    addiu $29,$29,{step}
    lui $26,{0x2400 if wide else 0x2000}
    mtc0 $26,$12
    ehb
again:
    li $26,21
    mthi $26
    li $26,33
    mtlo $26
    li $26,1
    ctc1 $26,$31
{fprs}
{gprs}
{snapshot(0)}
    syscall
{snapshot(size)}
    move $3,$sp
    li $4,68
compare:
    {load} $5,0($3)
    {load} $6,{size}($3)
    bne $5,$6,fail
    addiu $3,$3,{step}
    addiu $4,$4,-1
    bnez $4,compare
    nop
    lui $2,%hi(hits)
    lw $2,%lo(hits)($2)
    slti $3,$2,32
    bnez $3,again
    li $4,32
    bne $2,$4,fail
    li $2,0x1234
    b done
    nop
fail:
    li $2,0xdead
done:
    lui $3,0x8060
    sw $2,0($3)
    b .
    nop
"""


def mips():
    external_call(["-mprofile=mips-elf", "-march=mips32r2"], "irq",
                  ("mfhi", "mflo", "mthi", "mtlo", "cfc1", "ctc1", "eret"))
    folder = Path(__file__).resolve().parents[2] / "target/mips"
    for target in ("mips", "mipsel", "mips64el"):
        wide = "64" in target
        script = folder / ("bare-n64.ld" if wide else "bare.ld")
        cpu = "MIPS64R2-generic" if wide else "24Kf"
        isa = "-march=mips64r2" if wide else "-march=mips32r2"
        profile = target + ("-n64" if wide else "-elf")
        Path("start.s").write_text(mips_start(wide))
        run(clang, "-target", target + "-none-elf", isa, "-mno-abicalls", "-modd-spreg",
            "-c", "start.s", "-o", "start.o")
        for body in bodies:
            text = compile_entry(["-mprofile=" + profile, isa], "irq_nested", body)
            assert "eret" in text
            restores = [line.split(",")[-1] for line in text.splitlines()
                        if line.strip().startswith(("mtc0", "dmtc0"))]
            assert restores == ["$12", "$14"], restores
            run("ld.lld", "-T", script, "start.o", "entry.o", "-o", "image")
            monitor("qemu-system-" + target, "-M", "malta", "-cpu", cpu, "-m", "64M",
                    "-bios", "none", "-kernel", "image")
    text = compile_entry(["-mprofile=ps1"], "irq", "")
    assert "rfe" in text and "eret" not in text
    text = compile_entry(["-mprofile=n64"], "irq_nested", bodies[1])
    assert "dmfc0" in text and "eret" in text


emulator = "qemu-system-" + ("ppc" if arch == "powerpc" else arch)
if not shutil.which(emulator) or not shutil.which("ld.lld"):
    sys.exit(77)
profile = {"arm": "armv7-eabi", "aarch64": "aarch64-elf",
           "powerpc": "powerpc-eabi", "mips": "mips-elf"}[arch]
Path("bad.x").write_text('[[interrupt("irq")]] global void bad(u32 value) {}')
assert "no rule for parameter" in run(cc, "-mprofile=" + profile, "-S", "bad.x", fail=True)
if arch in ("arm", "aarch64"):
    arm_family()
elif arch == "powerpc":
    powerpc()
elif arch == "mips":
    mips()
