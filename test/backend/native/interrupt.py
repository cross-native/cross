# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise hardware entries with an interrupted register image."""
from pathlib import Path
import platform
import re
import subprocess
import sys

cc, arch = sys.argv[1:]


def run(*args, fail=False):
    p = subprocess.run(args, capture_output=True, text=True, timeout=30)
    assert bool(p.returncode) == fail, (args, p.returncode, p.stderr)
    return p.stderr if fail else p.stdout


def reject(text, message, *flags):
    Path("bad.x").write_text(text)
    err = run(cc, *flags, "-S", "bad.x", "-o", "bad.s", fail=True)
    assert "bad.x:1:" in err and message in err, err


def x86():
    target = ["-target", "x86_64-unknown-linux-gnu"]
    reject('[[interrupt("unknown")]] void h();', "interrupt, exception", *target)
    reject('[[interrupt("interrupt")]] void h(u32 a);', "no rule for parameter", *target)
    reject('[[interrupt("exception")]] void h(u64* f, u32 e);', "no rule for parameter 2", *target)
    reject('[[interrupt("interrupt")]] void h(); global void bad() { h(); }',
           "directly call interrupt", *target)
    reject('[[abi("hardware")]] void h();', "function-selectable", *target)
    Path("local.xm").write_text('abi "local" { inherits = "hardware"; interrupt = ["timer"]; }')
    Path("entry.x").write_text("""
struct frame { u64 ip; u64 cs; u64 flags; u64 sp; u64 ss; };
global volatile u64 count;
global volatile f64 sum;
[[abi("sysv_abi")]] global f64 work(f64 x);
[[interrupt("timer")]] global void leaf() { count += 1u64; }
[[interrupt("interrupt")]] global void floating(struct frame* f) {
    if (f->ip && (f->flags & 1024u64)) sum = work(sum);
}
[[interrupt("exception")]] global void fault(struct frame* f, u64 code) {
    [[aligned(64)]] stack volatile u8 buf[12288];
    buf[0] = 4u8;
    buf[12287] = 5u8;
    if (f->sp && code == 123u64 && ((u64)&buf[0] & 63u64) == 0u64)
        count += buf[0] + buf[12287];
}
global void (*vector)() = leaf;
""")
    flags = [*target, "--model=local.xm", "-fstack-clash-protection", "-fasynchronous-unwind-tables",
             "-fno-omit-frame-pointer", "-g", "-fcheck-machine-writes"]
    for level, frame in (("-O0", True), ("-O2", True), ("-O2", False)):
        options = [*flags, level]
        if not frame:
            options.append("-fomit-frame-pointer")
        run(cc, *options, "-S", "entry.x", "-o", "entry.s")
        text = Path("entry.s").read_text()
        assert text.count("iretq") == 3 and text.count("cld") >= 3
        leaf = text.split("leaf:", 1)[1].split("iretq", 1)[0]
        assert not re.search("xmm|mxcsr|fnsave", leaf), leaf
        run(cc, *options, "-c", "entry.x", "-o", "entry.o")
        if platform.system() == "Linux" and platform.machine() == "x86_64":
            native()


def native():
    regs = "rax rbx rcx rdx rbp rsi rdi r8 r9 r10 r11 r12 r13 r14 r15 rsp".split()
    code = [""".bss
.balign 64
before: .zero 648
.balign 64
after: .zero 648
.data
loops: .long 32
.text
.global work
work:
    pushfq
    pop %rax
    test $1024,%eax
    jnz fail
    fld1
    fstp %st(0)
    addsd one(%rip),%xmm0
    divsd three(%rip),%xmm1
    xor %r11,%r11
    ret
one: .double 1
three: .double 3
.global _start
_start:
    fninit
    fldpi
again:"""]
    for i in range(16):
        code.append(f"movdqa seed+{16*i}(%rip),%xmm{i}")
    for i, name in enumerate(("leaf", "floating", "fault")):
        for n, reg in enumerate(regs[:-1]):
            code.append(f"movabs ${0x123456789abcdef0 + n},%{reg}")
        code.extend(["std", "stc"])
        for area in ("before", "after"):
            code.extend([f"fxsave64 {area}(%rip)", "pushfq", f"popq {area}+512(%rip)"])
            for n, reg in enumerate(regs):
                code.append(f"mov %{reg},{area}+{520+8*n}(%rip)")
            if area == "before":
                code.extend(["pushq $0", "mov %ss,(%rsp)", "pushq before+640(%rip)", "pushfq",
                             "pushq $0", "mov %cs,(%rsp)", f"pushq $resume{i}"])
                if name == "fault":
                    code.append("pushq $123")
                code.extend([f"jmp {name}", f"resume{i}:"])
        code.extend(["cld", "lea before(%rip),%rsi", "lea after(%rip),%rdi",
                     "mov $81,%ecx", "repe cmpsq", "jne fail"])
    code.append("""
    decl loops(%rip)
    jnz again
    cmpq $320,count(%rip)
    jne fail
    movabs $0x4040000000000000,%rax
    cmp %rax,sum(%rip)
    jne fail
    xor %edi,%edi
    jmp exit
fail:
    mov $1,%edi
exit:
    mov $60,%eax
    syscall
.balign 16
seed:""")
    code.extend(f".quad {i+1}" for i in range(32))
    Path("start.s").write_text("\n".join(code) + "\n")
    run("as", "--64", "start.s", "-o", "start.o")
    run("ld", "start.o", "entry.o", "-o", "run")
    run("./run")


if arch == "x86_64":
    x86()
