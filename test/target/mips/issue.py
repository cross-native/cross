# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the logical pipes and pair costs of the MIPS tuning CPU."""
from pathlib import Path
import shutil
import subprocess
import sys


def run(*args, reject=False, triple='mipsel-unknown-elf'):
    p = subprocess.run([sys.argv[1], '-target', triple, *args],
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
flags = ['-fno-schedule-insns']


def words(assembly, name):
    code = assembly.split('\n' + name + ':\n')[1].split('.end ' + name)[0]
    return [line.strip() for line in code.splitlines() if line.startswith('\t') and not line.startswith('\t.')]


def body(*args, arch=target, level='-O2'):
    asm = run(*arch, level, *flags, *args, '-S', source, '-o', '-')
    return words(asm, 'chains')


tune = '-mtune=r5900'
scheduled = body(tune)
assert [s.split()[0] for s in scheduled] == ['sll', 'sll', 'xori', 'ori', 'jr', 'addu'], scheduled
assert body(tune, '-g') == scheduled
listed = body(tune, '-fasm-clocks')
assert [word.split('\t# clock ')[0] for word in listed[:-1]] == scheduled
assert [word.split('# clock ')[1] for word in listed[:-1]] == [
    f'{cycle} pair {slot}' for cycle in range(1, 4) for slot in (1, 2)]
assert listed[-1] == '# block 1 total 3 clocks'
assert body(tune, '-fasm-clocks', '-fno-asm-clocks') == scheduled
assert 'requires -S' in run(*target, tune, '-c', '-fasm-clocks', source, reject=True)
assert 'two-pipe schedule' in run(*target, option, '-mtune=plain', '-S', '-fasm-clocks', source, reject=True)
original = body(tune, '-fno-schedule-insns2')
assert sorted(original) == sorted(scheduled) and original != scheduled
assert body(option, '-mtune=plain') == original
model.write_text(resolved.replace('pipe.alu=3', 'pipe.alu=1'))
assert body(option, tune) == original
assert body(arch=['-mprofile=ps2-o32']) == scheduled
for goal in ('-Os', '-Oz'):
    assert sorted(body(tune, level=goal)) == sorted(body(tune, '-fno-schedule-insns2', level=goal))

# Start the longer chain first when both reads are ordinary. The
# equivalent volatile reads must retain source order through selection.
loads = Path('loads.x')
loads.write_text("""
[[noinline, runtime_only]] global u32 fold(const u32 *p, u32 x) {
    return (p[0] + x) ^ ((p[2] + 9) ^ 13);
}
[[noinline, runtime_only]] global u32 observed(const volatile u32 *p, u32 x) {
    u32 a = p[0];
    u32 b = p[2];
    return (a + x) ^ ((b + 9) ^ 13);
}
""")
assembly = run('-march=mips3', '-mabi=64', tune, '-O2', '-S', loads, '-o', '-',
               triple='mips64-unknown-linux-gnu')


for name, offsets in [('fold', ['8', '0']), ('observed', ['0', '8'])]:
    reads = [line.split(',')[1].split('(')[0] for line in words(assembly, name) if line.split()[0] == 'lw']
    assert reads == offsets, (name, reads)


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
run(*target, '-O2', *flags, tune, '-fcheck-machine-writes', '-c', source, '-o', 'parallel.o')
subprocess.run([sys.argv[2], '-target', 'mipsel-unknown-elf', *target, start, '-o', 'start.o'], check=True)
subprocess.run([sys.argv[3], '-e', '_start', 'start.o', 'parallel.o', '-o', 'parallel'], check=True)
subprocess.run([qemu, '-cpu', '24Kf', './parallel'], check=True, timeout=10)
