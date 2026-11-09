# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Runtime oracles use the label after each call and the caller's actual SP."""
import argparse
from pathlib import Path
import platform
import shutil
import subprocess

p = argparse.ArgumentParser()
p.add_argument('--cc', required=True)
p.add_argument('--as', dest='assembler', required=True)
p.add_argument('--ld', required=True)
p.add_argument('--arch', required=True)
p.add_argument('--output', type=Path, required=True)
p.add_argument('--level', default='-O2')
p.add_argument('--extra', action='append', default=[])
a = p.parse_args()
a.output.mkdir(parents=True, exist_ok=True)
source = Path(__file__).with_suffix('.x')
root = source.parents[2]

def run(args, **kw):
    r = subprocess.run([str(x) for x in args], capture_output=True, text=True, timeout=90, **kw)
    if r.returncode:
        raise RuntimeError(f'{args} (status {r.returncode})\n{r.stdout}\n{r.stderr}')
    return r.stdout + r.stderr

exact_stack = a.level != '-O0' and not any(x in a.extra for x in ['-fno-omit-frame-pointer', '-fno-register-allocation'])

names = ['address_leaf', 'address_nonleaf', 'address_inline', 'address_stack_leaf', 'address_stack', 'address_vla']
if a.arch == 'x86_64':
    if platform.system() != 'Linux' or platform.machine().lower() not in ('x86_64', 'amd64'):
        print('SKIP: x86-64 Linux native execution unavailable')
        raise SystemExit(0)
    if not shutil.which('ld.lld'):
        print('SKIP: ld.lld unavailable')
        raise SystemExit(0)
    flags = ['-target', 'x86_64-unknown-linux-gnu', '-mabi=sysv_abi']
    startup = '.text\n.globl _start\n_start:\n'
    for i, name in enumerate(names):
        startup += f'mov ${i + 1}, %ebx\nlea after_{i}(%rip), %rdi\nmov %rsp, %rsi\nmov $257, %rdx\ncall {name}\nafter_{i}:\n'
        # CALL pushes eight bytes. A frameless stack read returns entry RSP.
        startup += ('lea -8(%rsp), %rdi\n' if name == 'address_stack_leaf' else f'lea after_{i}(%rip), %rdi\n')
        startup += ('sub %rax, %rdi\ncmp $4096, %rdi\nja fail\n' if name == 'address_stack_leaf' and not exact_stack else 'cmp %rdi, %rax\njne fail\n')
    startup += 'xor %edi, %edi\njmp exit\nfail:\nmov %ebx, %edi\nexit:\nmov $60, %eax\nsyscall\n'
    startup += '.globl address_call\naddress_call:\nmov %rdi, %rax\nxor $19, %rax\n'
    for reg in ['rcx', 'rdx', 'rsi', 'rdi', 'r8', 'r9', 'r10', 'r11']:
        startup += f'mov $85, %{reg}\n'
    startup += 'ret\n'
    script = 'ENTRY(_start)\nSECTIONS { . = 0x400000; .text : { *(.text*) } .rodata : { *(.rodata*) } .data : { *(.data*) } .bss : { *(.bss*) } }\n'
    command = [a.output / 'test.elf']
elif a.arch == 'aarch64':
    qemu = shutil.which('qemu-system-aarch64')
    if not qemu:
        print('SKIP: qemu-system-aarch64 unavailable')
        raise SystemExit(0)
    flags = ['-target', 'aarch64-none-elf', '-mabi=aapcs64', '-mstrict-align']
    # The standard startup initializes memory and checks preserved registers.
    startup = '.text\n.globl test_main\ntest_main:\nstp x29, x30, [sp, #-16]!\nmov x29, sp\n'
    for i, name in enumerate(names):
        startup += f'adr x0, after_{i}\nmov x1, sp\nmov x2, #257\nbl {name}\nafter_{i}:\n'
        startup += ('mov x1, sp\n' if name == 'address_stack_leaf' else f'adr x1, after_{i}\n')
        startup += ('sub x1, x1, x0\ncmp x1, #4096\nb.hi fail\n' if name == 'address_stack_leaf' and not exact_stack else 'cmp x0, x1\nb.ne fail\n')
    startup += 'mov w0, #0\nb done\nfail:\nmov w0, #1\ndone:\nldp x29, x30, [sp], #16\nret\n'
    startup += '.globl address_call\naddress_call:\nmov x1, #19\neor x0, x0, x1\n'
    for reg in range(1, 19):
        startup += f'mov x{reg}, #85\n'
    startup += 'ret\n'
    script = (root / 'test/target/aarch64/codegen/bare.ld').read_text()
    run([a.assembler, '-target', 'aarch64-none-elf', root / 'test/target/aarch64/codegen/start.s', '-o', a.output / 'boot.o'])
    command = [qemu, '-M', 'virt', '-cpu', 'cortex-a57', '-nographic', '-semihosting', '-kernel', a.output / 'test.elf']
else:
    endian = 'little' if a.arch.endswith('-le') else 'big'
    abi = a.arch.removesuffix('-le').removesuffix('-be')
    wide = abi in ('n64', 'x64')
    qemu = shutil.which('qemu-system-mips64el' if endian == 'little' else 'qemu-system-mips64')
    if not qemu:
        print('SKIP: MIPS QEMU unavailable')
        raise SystemExit(0)
    target = ('mips64' if wide else 'mips') + ('el' if endian == 'little' else '') + '-unknown-elf'
    flags = ['-target', target, '-march=vr4300', '-mabi=' + abi]
    pointer_add = 'daddiu' if wide else 'addiu'
    startup = '.set noreorder\n.set noat\n.set mips3\n.section .text.boot,"ax",@progbits\n.globl _start\n_start:\nlui $29,0x8080\n'
    startup += f'{pointer_add} $29,$29,-64\nmfc0 $8,$12\nlui $9,0x2400\nor $8,$8,$9\nmtc0 $8,$12\nnop\nnop\nmove $16,$29\n'
    # Every shipped MIPS ABI carries these three integer inputs in a0-a2.
    for i, name in enumerate(names):
        startup += f'lui $4,%hi(after_{i})\n{pointer_add} $4,$4,%lo(after_{i})\nmove $5,$29\n{pointer_add} $6,$0,257\njal {name}\nnop\nafter_{i}:\n'
        if name == 'address_stack_leaf':
            startup += 'move $4,$29\n'
        else:
            startup += f'lui $4,%hi(after_{i})\n{pointer_add} $4,$4,%lo(after_{i})\n'
        startup += ('subu $4,$4,$2\nsltiu $4,$4,4096\nbeq $4,$0,fail\nnop\n' if name == 'address_stack_leaf' and not exact_stack else 'bne $2,$4,fail\nnop\n')
        startup += 'bne $29,$16,fail\nnop\n'
    startup += 'addiu $9,$0,80\nb print\nnop\nfail:\naddiu $9,$0,70\nprint:\nlui $8,0xbf00\nori $8,$8,0x0900\nsb $9,0($8)\nmove $4,$0\naddiu $2,$0,1\naddiu $25,$0,1\n.word 0x7000007f\nhalt:\nb halt\nnop\n'
    startup += '.globl address_call\naddress_call:\nxori $2,$4,19\n'
    for reg in [1, 3, *range(4, 16), 24, 25]:
        startup += f'addiu ${reg},$0,85\n'
    startup += 'jr $31\nnop\n'
    script = (root / ('test/target/mips/bare-n64.ld' if wide else 'test/target/mips/bare.ld')).read_text()
    command = [qemu, '-M', 'malta', '-cpu', 'MIPS64R2-generic', '-m', '64M', '-bios', 'none', '-display', 'none', '-serial', 'none', '-serial', 'none', '-serial', 'stdio', '-monitor', 'none', '-no-reboot', '-semihosting', '-kernel', a.output / 'test.elf']

startup_file = a.output / 'start.s'
startup_file.write_text(startup)
script_file = a.output / 'test.ld'
script_file.write_text(script)
run([a.cc, *flags, *a.extra, a.level, '-c', source, '-o', a.output / 'program.o'])
run([a.assembler, *flags, startup_file, '-o', a.output / 'start.o'])
objects = [a.output / 'start.o', a.output / 'program.o']
if a.arch == 'aarch64':
    objects.insert(0, a.output / 'boot.o')
linker = shutil.which('ld.lld') if a.arch == 'x86_64' else a.ld
run([linker, '-T', script_file, *objects, '-o', a.output / 'test.elf'])
if a.arch == 'x86_64':
    (a.output / 'test.elf').chmod(0o755)
if a.arch not in ('x86_64', 'aarch64') and not wide:
    # QEMU needs an ELF64 entry with the o32 entry's sign-extended address.
    objcopy = shutil.which('llvm-objcopy')
    if not objcopy:
        raise RuntimeError('llvm-objcopy is required for the o32 QEMU image')
    run([objcopy, '-O', 'binary', a.output / 'test.elf', a.output / 'image.bin'])
    wrapper = a.output / 'wrapper.s'
    wrapper.write_text('.section .text.boot,"ax",@progbits\n.globl _start\n_start:\n.incbin "' + (a.output / 'image.bin').resolve().as_posix() + '"\n')
    wide_target = 'mips64el-unknown-elf' if endian == 'little' else 'mips64-unknown-elf'
    run([a.assembler, '-target', wide_target, '-march=vr4300', '-mabi=n64', wrapper, '-o', a.output / 'wrapper.o'])
    run([a.ld, '-T', root / 'test/target/mips/bare-n64.ld', a.output / 'wrapper.o', '-o', a.output / 'wrapped.elf'])
    command[-1] = a.output / 'wrapped.elf'
result = run(command)
if a.arch not in ('x86_64', 'aarch64') and 'P' not in result:
    raise RuntimeError('MIPS address checks failed: ' + result)
print(a.arch, a.level, 'PASS')
