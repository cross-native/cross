# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the logical pipes and pair costs of the MIPS tuning CPU."""
from pathlib import Path
import shutil
import subprocess
import sys


def run(*args, reject=False):
    p = subprocess.run([sys.argv[1], '-target', 'mipsel-unknown-elf', *args],
                       capture_output=True, text=True)
    assert (p.returncode > 0 if reject else p.returncode == 0), (args, p.stderr)
    return p.stderr if reject else p.stdout


def entry(cpu, *args):
    return run(*args, '--print-model-entry=cpu:' + cpu)


model = Path('issue.xm')
option = '--model=' + str(model)
resolved = entry('r5900')
assert 'issue_width = 2;' in resolved
for cpu in ('5900', 'r5900'):
    desc = entry(cpu)
    for setting in ('pipe.alu=3', 'pipe.memory=2', 'pipe.mac0=1', 'pipe.mac1=2',
                    'pair.branch.eret=0', 'pair.wide.lzc=2', 'pair.cop2.move2=2'):
        assert f'"{setting}"' in desc, desc
model.write_text(resolved)
assert entry('r5900', option) == resolved
for bad in ('pipe.memory=0', 'pipe.alu=2', 'pair.wide.alu=3'):
    model.write_text(resolved.replace('pipe.memory=2', bad))
    assert 'invalid or duplicate schedule setting' in run(option, '--print-costs', reject=True)
model.write_text('cpu "plain" { architecture = "mips"; inherits = "r5900"; schedule = []; }')
assert 'schedule = [];' in entry('plain', option)

# Keep allocation identical. The final order can issue both shifts,
# both immediate operations and then the return with its delay slot.
source = Path('parallel.x')
source.write_text("""
[[noinline, runtime_only]] global u32 chains(u32 x, u32 y) {
    return (((x << 5) + 7) ^ 42) + (((y << 7) + 9) ^ 91);
}
global i32 test_entry() {
    return chains(3, 7) != 1055;
}
""")
target = ['-march=mips32r2', '-mabi=o32']
flags = ['-O2', '-fno-schedule-insns']


def body(*args, arch=target):
    asm = run(*arch, *flags, *args, '-S', source, '-o', '-')
    code = asm.split('\nchains:\n')[1].split('.end chains')[0]
    return [line.strip() for line in code.splitlines() if line.startswith('\t') and not line.startswith('\t.')]


tune = '-mtune=r5900'
scheduled = body(tune)
assert [s.split()[0] for s in scheduled] == ['sll', 'sll', 'xori', 'ori', 'jr', 'addu'], scheduled
assert body(tune, '-g') == scheduled
original = body(tune, '-fno-schedule-insns2')
assert sorted(original) == sorted(scheduled) and original != scheduled
assert body(option, '-mtune=plain') == original
model.write_text(resolved.replace('pipe.alu=3', 'pipe.alu=1'))
assert body(option, tune) == original
assert body(arch=['-mprofile=ps2-ee']) == scheduled

qemu = shutil.which('qemu-mipsel')
if not qemu:
    sys.exit(77)
start = Path('start.s')
start.write_text("""
.set noreorder
.text
.globl _start
_start:
    addiu $sp,$sp,-16
    jal test_entry
    nop
    move $a0,$v0
    li $v0,4001
    syscall
""")
run(*target, *flags, tune, '-fcheck-machine-writes', '-c', source, '-o', 'parallel.o')
subprocess.run([sys.argv[2], '-target', 'mipsel-unknown-elf', *target, start, '-o', 'start.o'], check=True)
subprocess.run([sys.argv[3], '-e', '_start', 'start.o', 'parallel.o', '-o', 'parallel'], check=True)
subprocess.run([qemu, '-cpu', '24Kf', './parallel'], check=True, timeout=10)
