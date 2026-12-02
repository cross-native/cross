# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Native ELF source names across mangling models, partial links and order seeds."""
from pathlib import Path
import shutil
import struct
import subprocess
import sys

arch, cc, assembler, linker, directory = sys.argv[1:]
root = Path(directory).resolve()
root.mkdir(parents=True, exist_ok=True)
mips = arch == 'mips'
target = {'mips': 'mips-unknown-elf', 'aarch64': 'aarch64-none-elf',
          'x86_64': 'x86_64-unknown-linux-gnu'}[arch]
cc_flags = ['-mprofile=n64'] if mips else ['-target', target]
as_flags = ['-march=vr4300', '-mabi=32'] if mips else []


def write(name, content):
    (root / name).write_text(content)


def run(*command, contains=(), failure=False):
    result = subprocess.run(command, cwd=root, capture_output=True, text=True)
    assert bool(result.returncode) == failure, (command, result.stdout, result.stderr)
    for text in contains:
        assert text in result.stderr, (text, result.stderr)
    return result


def read_elf(file):
    binary = (root / file).read_bytes()
    assert binary[:4] == b'\x7fELF'
    wide = binary[4] == 2
    order = '>' if binary[5] == 2 else '<'
    header = struct.unpack_from(order + ('HHIQQQIHHHHHH' if wide else 'HHIIIIIHHHHHH'), binary, 16)
    table, stride, count, strtab = header[5], header[10], header[11], header[12]
    sections = [struct.unpack_from(order + ('IIQQQQIIQQ' if wide else 'IIIIIIIIII'),
                                   binary, table + i * stride) for i in range(count)]

    def name(pos):
        start = sections[strtab][4] + pos
        return binary[start:binary.index(b'\0', start)].decode()

    return {name(section[0]): section for section in sections}


write('unit.x', '''
namespace orbit {
    global i32 displacement = 19;
    [[noinline]] i32 helper(i32 n) { return n + displacement; }
    [[noinline]] global i32 compute(i32 n) { return helper(n) * 7; }
}
[[link_name("probe_start")]] global i32 launch(i32 n) { return orbit::compute(n); }
[[link_name("discarded_code")]] global i32 forgotten() { return 42; }
''')
write('image.ld', '''
extern(source("orbit::compute"), optional(source("orbit::gone")));
global _gp = 0x80008000;
image test (.v = 0x80000400, .p = 0) {
    local   { *(source("orbit::helper")) };
    public  { *(source("orbit::compute")) };
    values  { *(source("orbit::displacement")) };
    rest    { *(.text* .data* .sdata* .rodata* .eh_frame*) };
    [[noload]] zero { *(.bss* .sbss* COMMON) };
}
''')
write('gnu.ld', '''
ENTRY(probe_start)
_gp = 0x80008000;
EXTERN(source("orbit::compute") optional("retired_link_name"))
SECTIONS {
    .text 0x80000400 : { *(.text*) }
    .data : { *(.data* .sdata*) }
}
''')
write('partials.ld', '''
SECTIONS {
    .isolated : { *(source("orbit::helper")) }
    .entry : { *(source("orbit::compute")) }
    .values : { *(source("orbit::displacement")) }
}
''')
write('partial-image.ld', '''
global _gp = 0x80008000;
image test (.v = 0x80000400, .p = 0) {
    local { *(source("orbit::helper")) };
    public { *(source("orbit::compute")) };
    values { *(source("orbit::displacement")) };
    rest { *(.text* .data* .sdata* .rodata* .eh_frame*) };
    [[noload]] zero { *(.bss* .sbss* COMMON) };
}
''')
write('counts.prof', 'orbit::helper:2700:339\norbit::compute:44:17\nlaunch:500:11\n')
flags = ['-O2', '-ffunction-sections', '-fdata-sections']
plain = None
for model in ('plain', 'cross', 'simple', 'itanium', 'msvc'):
    obj = model + '.o'
    run(cc, *cc_flags, *flags, '-mmangling=' + model, '-c', 'unit.x', '-o', obj)
    assert '.cross.names' in read_elf(obj)

    elf = model + '.elf'
    run(linker, '-T', 'image.ld', '-e', 'probe_start', obj, '-o', elf)
    sec = read_elf(elf)
    assert '.cross.names' not in sec
    sizes = tuple(sec['test.' + name][5] for name in ('local', 'public', 'values'))
    assert all(sizes) and sizes[-1] == 4
    if plain is None:
        plain = sizes
    assert sizes == plain, (model, sizes, plain)

    partial = model + '-r.o'
    run(linker, '-r', '-T', 'partials.ld', obj, '-o', partial)
    assert '.cross.names' in read_elf(partial)
    run(linker, '-T', 'partial-image.ld', '-e', 'probe_start', partial, '-o', model + '-r.elf')
    sec = read_elf(model + '-r.elf')
    assert all(sec['test.' + name][5] for name in ('local', 'public', 'values'))

    order = model + '.order'
    report = model + '.order.tsv'
    seed = ['--section-order-seed=plain.order'] if model != 'plain' else []
    run(linker, '-T', 'gnu.ld', '--sample-profile=counts.prof',
        '--print-section-order=' + order, '--section-order-slack=64',
        '--section-order-report=' + report, *seed, obj, '-o', model + '-order.elf')
    fragment = (root / order).read_text()
    for name in ('orbit::helper', 'orbit::compute', 'launch'):
        assert f'*(source("{name}"))' in fragment, (model, fragment)
    if model != 'plain':
        assert fragment == (root / 'plain.order').read_text(), (model, fragment)
        assert '\nremoved\t' not in (root / report).read_text()
    write('reuse.ld', 'ENTRY(probe_start)\n_gp = 0x80008000; SECTIONS { .text 0x80000400 : { INCLUDE ' + order +
          ' *(.text*) } .data : { *(.data* .sdata*) } }\n')
    run(linker, '-T', 'reuse.ld', obj, '-o', model + '-reuse.elf')

write('unrenamed.x', 'namespace orbit { global i32 constant() { return 19; } }\n')
run(cc, *cc_flags, *flags, '-mmangling=plain', '-S', 'unrenamed.x', '-o', 'plain.s')
assert '.cross.names' not in (root / 'plain.s').read_text()
run(cc, *cc_flags, *flags, '-mmangling=plain', '-c', 'unrenamed.x', '-o', 'unrenamed.o')
assert '.cross.names' not in read_elf('unrenamed.o')
run(cc, *cc_flags, *flags, '-mmangling=itanium', '-S', 'unit.x', '-o', 'names.s')
assert '.section .cross.names,"e",@progbits' in (root / 'names.s').read_text()
run(assembler, '-target', target, *as_flags, 'names.s', '-o', 'names.o')
assert '.cross.names' in read_elf('names.o')
if not mips:
    assert (root / 'names.o').read_bytes() == (root / 'itanium.o').read_bytes()
run(linker, '-T', 'image.ld', '-e', 'probe_start', 'names.o', '-o', 'names.elf')
assert all(read_elf('names.elf')['test.' + name][5] for name in ('local', 'public', 'values'))
run(cc, *cc_flags, *flags, '-mmangling=itanium', '-S', '-fno-emit-source-names',
    'unit.x', '-o', 'disabled.s')
assert (root / 'names.s').read_text().split('.section .cross.names,')[0] == (root / 'disabled.s').read_text()
run(cc, *cc_flags, *flags, '-c', '-mmangling=plain', '-fno-emit-source-names', 'unit.x', '-o', 'disabled.o')
assert '.cross.names' not in read_elf('disabled.o')
run(linker, '--gc-sections', '-T', 'gnu.ld', 'itanium.o', '-o', 'gc.elf')
assert b'discarded_code\0' not in (root / 'gc.elf').read_bytes()
write('link-counts.prof', 'orbit::helper:2700:339\norbit::compute:44:17\nprobe_start:500:11\n')
run(linker, '-T', 'gnu.ld', '--sample-profile=link-counts.prof',
    '--print-section-order=link.order', 'disabled.o', '-o', 'link-order.elf')
assert '*(source("orbit::compute"))' in (root / 'link.order').read_text()
# Import a fragment from a linker that emitted namespaced section names bare.
write('legacy.order', '*(.text.orbit::helper)\n*(.text.orbit::compute)\n*(.text.probe_start)\n')
run(linker, '-T', 'gnu.ld', '--sample-profile=link-counts.prof',
    '--print-section-order=legacy-seed.order', '--section-order-seed=legacy.order',
    'plain.o', '-o', 'legacy-seed.elf')

# Read each fragment in its enclosing image context. The prefix exercises
# section-relative stable slots at a nonzero run address.
write('wrapper.ld', 'INCLUDE image-order.ld\n')
write('image-order.ld', '''
INCLUDE constants.ld
image ordered (.v = origin) { INCLUDE body.ld }
''')
write('constants.ld', 'origin = 0x80000400; global _gp = origin + 0x8000;\n')
write('body.ld', '''
 text {
     u32(0x12345678);
     INCLUDE "selectors.ld"
     KEEP(bundle:*(.text*))
 };
 rest { *:*(*) };
''')
write('selectors.ld', 'INCLUDE generated.order\n')
order_path = root / 'generated.order'
order_path.unlink(missing_ok=True)
image_link = [linker, '-T', 'wrapper.ld', '-e', 'probe_start', 'bundle=plain.o']
generate = [*image_link, '--sample-profile=counts.prof', '--print-section-order=generated.order']
for mode, options in (
        ('fresh', []), ('repeat', []),
        ('import', ['--section-order-seed=generated.order', '--section-order-slack=32']),
        ('seeded', ['--section-order-seed=generated.order', '--section-order-report=image-report.tsv'])):
    run(*generate, *options, '-o', 'generated.elf')
    fragment = order_path.read_text()
    for name in ('orbit::helper', 'orbit::compute', 'launch'):
        assert f'KEEP(bundle:*(source("{name}")))' in fragment, fragment
    if mode in ('repeat', 'seeded'):
        assert fragment == previous_fragment
    previous_fragment = fragment
    run(*image_link, '-o', 'consumed.elf')
    assert (root / 'generated.elf').read_bytes() == (root / 'consumed.elf').read_bytes()
assert 'cross-order-slot' in fragment and 'ordered.text' in (root / 'image-report.tsv').read_text()

write('strict.ld', '''
ENTRY(probe_start)
_gp = 0x80008000;
EXTERN("orbit::compute")
SECTIONS { .text 0x80000400 : { *(.text.orbit::compute) *(.text*) } }
''')
run(linker, '--fatal-warnings', '-T', 'strict.ld', 'itanium.o', '-o', 'bad.elf',
    contains=('strict.ld:4:', "EXTERN symbol 'orbit::compute' matches no definition",
              'strict.ld:5:', "input section '.text.orbit::compute' matches no input section"),
    failure=True)
run(linker, '--fatal-warnings', '-T', 'strict.ld', 'plain.o', '-o', 'direct.elf')
write('strict.ld', '''
ENTRY(probe_start)
_gp = 0x80008000;
EXTERN(orbit::compute)
SECTIONS { .text 0x80000400 : { *(.text*) } }
''')
run(linker, '-T', 'strict.ld', 'plain.o', '-o', 'invalid.elf',
    contains=('expected a symbol name',), failure=True)
write('optional.ld', '''
ENTRY(probe_start)
_gp = 0x80008000;
EXTERN(optional("orbit::missing"))
SECTIONS { .text 0x80000400 : { *(optional(.text.orbit::missing)) *(.text*) } }
''')
run(linker, '--fatal-warnings', '-T', 'optional.ld', 'itanium.o', '-o', 'optional.elf')

if ar := shutil.which('ar'):
    run(ar, 'rcs', 'liborbit.a', 'itanium.o')
    write('archive.ld', '_gp = 0x80008000; EXTERN(source("orbit::compute")) SECTIONS { .text 0x80000400 : { *(.text*) } }\n')
    run(linker, '-e', 'probe_start', '-T', 'archive.ld', 'liborbit.a', '-o', 'archive.elf')
    assert read_elf('archive.elf')['.text'][5] > 0

# Distinct local symbols can have the same link name after a partial link.
# The section and offset keep their source identities distinct.
width = 4 if mips else 8
align = 2 if mips else 3
for file, byte in [('left', 1), ('right', 2)]:
    write(file + '.s', f'''\
.section .unique.{file},"a",@progbits
.type same_local,@object
same_local:
.type alternate,@object
.set alternate,same_local
.byte {byte}
.section .cross.names,"e",@progbits
.p2align {align}
.4byte 1
.4byte 2
.{width}byte same_local
.asciz "same_local"
.asciz "{file}::slot"
.p2align {align}
.{width}byte alternate
.asciz "alternate"
.asciz "{file}::alias"
.p2align {align}
''')
    run(assembler, '-target', target, *as_flags, file + '.s', '-o', file + '.o')
write('distinct.ld', '''
SECTIONS {
    .left : { *(.unique.left) }
    .right : { *(.unique.right) }
}
''')
run(linker, '-r', '-T', 'distinct.ld', 'left.o', 'right.o', '-o', 'combined.o')
write('distinct-image.ld', '''
image left (.v = 0x80000400, .p = 0) { data { *(source("left::slot") source("left::alias")) }; }
image right (.v = 0x80000401, .p = 1) { data { *(source("right::slot")) }; }
''')
run(linker, '-T', 'distinct-image.ld', 'combined.o', '-o', 'left=left.bin',
    '-o', 'right=right.bin')
assert (root / 'left.bin').read_bytes() == b'\x01'
assert (root / 'right.bin').read_bytes() == b'\x02'

for side, value in [('first', 3), ('second', 11)]:
    write(f'numbered-{side}.x', f'''
[[noinline]] static i32 repeated(in i32 n) {{ return n + {value}; }}
global i32 numbered_{side}(in i32 n) {{ return repeated(n); }}
''')
write('numbered.ld', '''
SECTIONS {
    .first : { *(source("repeated")) }
    .second : { *(source("repeated.1")) }
}
''')
numbered = []
for model in ('plain', 'itanium'):
    run(cc, *cc_flags, *flags, '-fno-eval-calls', '-mmangling=' + model, '-c',
        'numbered-first.x', 'numbered-second.x', '-o', 'numbered.o')
    assert ('.cross.names' in read_elf('numbered.o')) == (model != 'plain')
    run(linker, '--fatal-warnings', '-r', '-T', 'numbered.ld', 'numbered.o', '-o', 'numbered-r.o')
    data = (root / 'numbered-r.o').read_bytes()
    sections = read_elf('numbered-r.o')
    parts = []
    for name in ('.first', '.second'):
        offset, size = sections[name][4:6]
        parts.append(data[offset:offset + size])
    numbered.append(parts)
assert numbered[0] == numbered[1] and numbered[0][0] != numbered[0][1]

prefix = {'mips': 'mips64-elf-', 'aarch64': 'aarch64-linux-gnu-', 'x86_64': 'x86_64-linux-gnu-'}[arch]
system_as, system_ld = shutil.which(prefix + 'as'), shutil.which(prefix + 'ld')
if system_as and system_ld:
    system_flags = ['-32', '-march=vr4300'] if mips else []
    run(system_as, *system_flags, 'names.s', '-o', 'system.o')
    for side in ('left', 'right'):
        run(system_as, *system_flags, side + '.s', '-o', side + '-system.o')
    run(system_ld, '-r', 'left-system.o', 'right-system.o', '-o', 'system-r.o')
    assert read_elf('system-r.o')['.cross.names'][6] == 0
    run(linker, '--fatal-warnings', '-T', 'distinct-image.ld', 'system-r.o',
        '-o', 'left=system-left.bin', '-o', 'right=system-right.bin')
    assert (root / 'system-left.bin').read_bytes() == b'\x01'
    assert (root / 'system-right.bin').read_bytes() == b'\x02'
    run(system_ld, '-r', 'system.o', '-o', 'system-unit-r.o')
    run(linker, '-T', 'image.ld', '-e', 'probe_start', 'system-unit-r.o', '-o', 'system.elf')
    assert all(read_elf('system.elf')['test.' + name][5] for name in ('local', 'public', 'values'))

if arch == 'x86_64':
    if system_as and system_ld:
        for side in ('left', 'right'):
            write(f'generic-{side}.x', f'''
namespace orbit {{
    [[noinline]] global T adapt<T>(in T value) {{ return value + 3i32; }}
}}
global i32 caller_{side}(in i32 n) {{ return orbit::adapt<i32>(n); }}
''')
            run(cc, *cc_flags, *flags, '-fno-eval-calls', '-mmangling=itanium', '-S',
                f'generic-{side}.x', '-o', f'generic-{side}.s')
            run(system_as, f'generic-{side}.s', '-o', f'generic-{side}.o')
        run(linker, '-r', 'generic-left.o', '-o', 'generic-cross-r.o')
        run(system_ld, '-r', 'generic-cross-r.o', 'generic-right.o', '-o', 'generic-gnu-r.o')
        write('generic.ld', 'SECTIONS { .part 0x400000 : { *(source("orbit::adapt*")) } }\n')
        run(linker, '-T', 'generic.ld', '-e', '0x400000', 'generic-gnu-r.o', '-o', 'generic-source.elf')
        assert read_elf('generic-source.elf')['.part'][5] > 0

    fixture = Path(__file__).resolve().parents[1] / 'middle/call_cloning.x'
    run(cc, *cc_flags, '-O3', '-ffunction-sections', '-mmangling=itanium', '-c', fixture, '-o', 'clone.o')
    write('part.ld', 'SECTIONS { .part : { *(source("clone_target.const.0_1")) } }\n')
    run(linker, '--fatal-warnings', '-r', '-T', 'part.ld', 'clone.o', '-o', 'clone-r.o')
    assert read_elf('clone-r.o')['.part'][5] > 0

if mips:
    fixture = Path(__file__).resolve().parents[1] / 'target/mips/hot_cold.x'
    profile = fixture.with_suffix('.prof').read_text().split('cold_calls:', 1)[0]
    write('cold.prof', profile.replace('cold_returns:', '_Z12cold_returnsjj:'))
    run(cc, *cc_flags, *flags, '-mmangling=itanium', '-fprofile-sample-use=cold.prof',
        '-c', fixture, '-o', 'cold.o')
    write('part.ld', 'SECTIONS { .part : { *(source("cold_returns.cold")) } }\n')
    run(linker, '--fatal-warnings', '-r', '-T', 'part.ld', 'cold.o', '-o', 'cold-r.o')
    assert read_elf('cold-r.o')['.part'][5] > 0
