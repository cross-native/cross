# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check memory costs and the load delay of an R3000 with uncached RAM."""
from pathlib import Path
import shutil
import subprocess
import sys


def run(*args):
    return subprocess.check_output([sys.argv[1], *args], text=True)


for cpu, issue in [('ps1', 5), ('r3000', 1)]:
    costs = run('-mprofile=ps1', '-mtune=' + cpu, '--print-costs')
    for name in ['lb', 'lbu', 'lh', 'lhu', 'lw', 'lwl', 'lwr']:
        assert f'{name}  latency: 2  issue: {issue}  available: yes' in costs, (cpu, name)
    assert 'sw  latency: 1  issue: 1  available: yes' in costs

model = run('-mprofile=ps1', '--print-model-entry=cpu:ps1')
assert 'cache "l1i"' in model and 'size = 4096;' in model and 'line = 16;' in model
assert 'memory "scratchpad"' in model and 'size = 1024;' in model and 'holds = ["data"];' in model
assert f"address = {0x1f800000};" in model

source = Path('depend.x')
source.write_text('global u32 depend(const u32 *p) { return *p + 7; }\n')
assembly = run('-mprofile=ps1', '-O2', '-S', source, '-o', '-')
code = assembly.split('\ndepend:\n')[1].split('.end depend')[0]
ops = [line.split()[0] for line in code.splitlines() if line.startswith('\t') and not line.startswith('\t.')]
assert ops == ['lw', 'jr', 'addiu'], ops

# Every value in the ring is live across the loop. Each new value
# also reads the head. Prefer spilling a less frequently read value.
count = 26
names = [f'v{i}' for i in range(count)]
initial = list(range(1, count + 1))
values = initial.copy()
for _ in range(7):
    for i in range(count):
        values[i] = ((values[i] ^ values[(i + 1) % count]) + (values[0] << 3)) & 0xffffffff
checksum = 0
for value in values:
    checksum ^= value

source = Path('ring.x')
source.write_text('\n'.join([
    '[[noinline, runtime_only]] global u32 ring(const u32 *a, u32 n) {',
    *(f'    u32 {name} = a[{i}];' for i, name in enumerate(names)),
    '    for (u32 i = 0; i < n; ++i) {',
    *(f'        {name} = ({name} ^ {names[(i+1) % count]}) + (v0 << 3);'
      for i, name in enumerate(names)),
    '    }',
    '    return ' + ' ^ '.join(names) + ';',
    '}',
    f'global u32 inputs[{count}] = {{' + ', '.join(map(str, initial)) + '};',
    """[[noinline, runtime_only]]
global u32 tail(const u8 *a, u32 start, u32 stop) {
    if (start >= stop) return 0;
    u32 left = 4;
    while (left && a[start + left - 1] == 2u8) --left;
    return left * 256 + a[start + 3];
}
global u8 bytes[5] = {1, 2, 2, 2, 3};
global volatile u32 out_value;
[[noinline, runtime_only, weak]]
global u32 opaque(u32 x) {
    out_value = x;
    return x + 1;
}
[[always_inline]]
static void find(const u32 *src, u32 n, u32 *p, u32 *q) {
    for (u32 i = 0; i < n; i++) {
        if (src[i] >= *p) {
            *p = src[i];
            *q = i;
        }
    }
}
[[noinline, runtime_only]]
global u32 pick(const u32 *src, u32 n) {
    u32 v = 10, w = 7;
    find(src, n, &v, &w);
    return opaque(v + w);
}
global u32 test_entry() {
    if (pick(inputs, 26) != 52 || pick(inputs, 0) != 18) return 2;
    if (tail(bytes, 0, 5) != 258 || tail(bytes, 1, 5) != 1027) return 1;
    return ring(inputs, 7) != """ + str(checksum) + 'u32; }',
]))

cpu = Path('ram.xm')
cpu.write_text('cpu "slow" { architecture = "mips"; inherits = "r3000"; '
               'instruction "lw" { latency = 2; issue = 5; } '
               'instruction "lbu" { latency = 2; issue = 5; } }')
target = ['-target', 'mipsel-unknown-elf', '-march=r3000', '-mabi=o32', '-msoft-float']
flags = [*target, '--model=' + str(cpu), '-fcheck-machine-writes']


def reloads(tune, level):
    asm = run(*flags, '-mtune=' + tune, level, '-S', source, '-o', '-')
    body = asm.split('\nring:\n')[1].split('.end ring')[0]
    return sum(line.startswith('\tlw\t') and '($sp)' in line for line in body.splitlines())


assert reloads('slow', '-O2') < reloads('r3000', '-O2')
assert reloads('slow', '-Os') == reloads('r3000', '-Os')

# Copying the test to the loop entry makes its first read available
# at the exit. Only the longer reload pays for the extra instructions.
def first_offset(*options):
    asm = run(*flags, *options, '-O2', '-S', source, '-o', '-')
    body = asm.split('\ntail:\n')[1].split('.end tail')[0]
    return int(body.split('\tlbu\t')[1].split(',')[1].split('(')[0])


assert first_offset('-mtune=slow') == 3
assert first_offset('-mtune=r3000') == -1
assert first_offset('-mtune=slow', '-fno-tree-loop-rotate') == -1

# The two output pointers disappear after inlining. Even though pick
# calls opaque, repeated loop accesses can pay for a preserved register.
def uses_frame(*options):
    asm = run(*flags, *options, '-O2', '-S', source, '-o', '-')
    body = asm.split('\npick:\n')[1].split('.end pick')[0]
    return '($sp)' in body


assert not uses_frame('-mtune=slow')
assert uses_frame('-mtune=r3000')
assert uses_frame('-mtune=slow', '-fno-tree-sra')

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
run(*flags, '-mtune=slow', '-O2', '-c', source, '-o', 'ring.o')
subprocess.run([sys.argv[2], *target, start, '-o', 'start.o'], check=True)
subprocess.run([sys.argv[3], '-e', '_start', 'start.o', 'ring.o', '-o', 'ring'], check=True)
subprocess.run([qemu, '-cpu', '24Kf', './ring'], check=True, timeout=10)
