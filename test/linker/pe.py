# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""AMD64 PE32+ images, GNU and short imports, and MinGW-w64 startup."""
from pathlib import Path
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

cc, assembler, ld, mc, family, directory = sys.argv[1:]
root = Path(directory).resolve()
root.mkdir(exist_ok=True, parents=True)
target = 'x86_64-w64-windows-gnu'


def run(*args, fail=None, env=None):
    result = subprocess.run(args, cwd=root, text=True, capture_output=True, env=env, timeout=90)
    if fail:
        assert result.returncode and fail in result.stderr, (args, result.stderr)
    else:
        assert not result.returncode, (args, result.stdout, result.stderr)
    return result.stdout


def assemble(name, source):
    (root / (name + '.s')).write_text(source)
    run(assembler, '-target', target, name + '.s', '-o', name + '.o')


def image(name):
    data = (root / name).read_bytes()
    nt, = struct.unpack_from('<I', data, 60)
    assert data[:2] == b'MZ' and data[nt:nt + 4] == b'PE\0\0'
    machine, count, timestamp, symbols, entries, length, flags = struct.unpack_from('<HHIIIHH', data, nt + 4)
    assert (machine, timestamp, symbols, entries, length) == (0x8664, 0, 0, 0, 240)
    opt = data[nt + 24:nt + 24 + length]
    assert struct.unpack_from('<H', opt) == (0x20b,)
    assert struct.unpack_from('<II', opt, 104) == (0, 16)
    parts = {}
    end, raw = 4096, struct.unpack_from('<I', opt, 60)[0]
    for i in range(count):
        at = nt + 24 + length + i * 40
        label, size, address, length_on_disk, offset = struct.unpack_from('<8sIIII', data, at)
        label = label.rstrip(b'\0').decode()
        assert address == end and size and label not in parts
        end += (size + 4095) & ~4095
        assert offset == (raw if length_on_disk else 0)
        if offset:
            assert length_on_disk == (size + 511) & ~511
            raw += length_on_disk
            assert not any(data[offset + size:raw])
        attributes, = struct.unpack_from('<I', data, at + 36)
        parts[label] = (address, data[offset:offset + size] if offset else b'', attributes)
    assert raw == len(data) and struct.unpack_from('<I', opt, 56) == (end,)
    return flags, opt, parts


def check_format():
    assemble('start', '''
.text
.globl mainCRTStartup
mainCRTStartup: ret
.section .text$late,"xr"
late: ret
.section .text$dead,"xr"
dead: ret
.section .pdata.startup,"dr"
.rva late,late+1,unwind
.rva dead,dead+1,unused
.rva mainCRTStartup,mainCRTStartup+1,unwind
.section .xdata.startup,"dr"
unwind: .long 1
.section .xdata$dead,"dr"
unused: .long 42
.data
.globl fields
fields: .quad late, __ImageBase
.rva mainCRTStartup
.secidx unwind
.secrel32 unwind+1
.zero 4070
.quad mainCRTStartup
.bss
.globl space
space: .zero 32
''')
    args = ['--gc-sections', '--fatal-warnings', '-u', 'fields', '-u', 'space', 'start.o']
    run(ld, *args, '-o', 'default.exe')
    run(ld, '-m', 'i386pep', '--no-insert-timestamp', *args, '-o', 'app=named.exe')
    assert (root / 'named.exe').read_bytes() == (root / 'default.exe').read_bytes()
    flags, opt, parts = image('default.exe')
    assert flags == 0x22 and struct.unpack_from('<HH', opt, 68) == (3, 0x8160)
    base = 0x140000000
    assert struct.unpack_from('<IIQII', opt, 16) == (4096, 4096, base, 4096, 512)
    assert list(parts) == ['.text', '.data', '.rdata', '.pdata', '.xdata', '.bss', '.idata', '.reloc']
    assert parts['.text'][2] == 0x60000020 and parts['.rdata'][2] == 0x40000040
    assert parts['.bss'][1:] == (b'', 0xc0000080)
    data, fields, _ = parts['.data']
    pointer, origin, rva, index, offset = struct.unpack_from('<QQIHI', fields)
    assert (origin, rva, index, offset) == (base, 4096, 5, 1)
    late = pointer - base
    unwind, info, _ = parts['.xdata']
    assert late > rva and info == struct.pack('<I', 1)
    pdata, rows, _ = parts['.pdata']
    assert rows == struct.pack('<6I', rva, rva + 1, unwind, late, late + 1, unwind)
    reloc, blocks, _ = parts['.reloc']
    assert blocks == struct.pack('<IIHHIIHH', data, 12, 0xa000, 0xa008, data + 4096, 12, 0xa000, 0)
    expected = {1: (parts['.idata'][0], 20), 3: (pdata, 24), 5: (reloc, 24)}
    for i in range(16):
        assert struct.unpack_from('<II', opt, 112 + i * 8) == expected.get(i, (0, 0))
    run(ld, *args, '--subsystem=windows:6.1', '--major-os-version', '6', '--minor-os-version=2',
        '--image-base', '0x180000000', '--disable-dynamicbase', '--disable-nxcompat',
        '--stack=0x300000,8192', '--heap', '65536,4096', '-o', 'fixed.exe')
    flags, opt, parts = image('fixed.exe')
    assert flags == 0x23 and '.reloc' not in parts and not any(opt[152:160])
    assert struct.unpack_from('<Q', opt, 24) == (0x180000000,)
    assert struct.unpack_from('<6H', opt, 40) == (6, 2, 0, 0, 6, 1)
    assert struct.unpack_from('<HH4Q', opt, 68) == (2, 0x8000, 0x300000, 8192, 65536, 4096)
    run(ld, *args, '--subsystem', 'console', '--disable-high-entropy-va', '--nxcompat',
        '--major-subsystem-version=10', '--minor-subsystem-version', '1',
        '-DPE_DYNAMIC_BASE=0', '--dynamicbase', '-DPE_SUBSYSTEM=2', '-o', 'override.exe')
    _, opt, _ = image('override.exe')
    assert struct.unpack_from('<HH', opt, 48) == (10, 1)
    assert struct.unpack_from('<HH', opt, 68) == (2, 0x8140)
    for option in ['--subsystem=missing', '--stack=1,', '--heap=-1', '--minor-os-version=65536']:
        run(ld, option, *args, fail='invalid value')
    run(ld, '--image-base=1', *args, fail='64 KiB aligned')
    run(ld, '-r', 'start.o', fail='static final link')
    run(ld, *args, '--disable-high-entropy-va', '--high-entropy-va', '--disable-nxcompat', '--nxcompat',
        '--subsystem', '2', '-UPE_SUBSYSTEM', '-o', 'reset.exe')
    assert (root / 'reset.exe').read_bytes() == (root / 'default.exe').read_bytes()

    assemble('small', '.text\n.globl boot\nboot: ret\n.data\n.long boot\n')
    run(ld, '-e', 'boot', '--image-base=0x400000', 'small.o', fail='cannot be rebased')
    run(ld, '-e', 'boot', '--image-base=0x400000', '--disable-dynamicbase', 'small.o', '-o', 'small.exe')
    custom = '''
global __ImageBase = PE_IMAGE_BASE;
image tool [[format(pe, dynamic_base = 0, subsystem = PE_SUBSYSTEM), entry(boot)]]
           (.v = __ImageBase + 4096) {
    [[name(".code")]] code { *(.text) };
    [[align(4096)]] data { *(.data) };
}
'''
    def link(script, fail=None):
        (root / 'tool.ld').write_text(script)
        run(ld, '-T', 'tool.ld', 'small.o', '--image-base=0x400000', '--subsystem=windows',
            '-o', 'tool.exe', fail=fail)
    link(custom)
    _, opt, parts = image('tool.exe')
    assert list(parts) == ['.code', 'data'] and struct.unpack_from('<H', opt, 68) == (2,)
    link(custom.replace('align(4096)', 'align(16384)'), 'must be adjacent')
    link(custom.replace('.code', 'long_name'), 'exceeds eight bytes')
    link('format pe() {}\n' + custom, 'requires [[replaces]]')


def find(tool):
    path = shutil.which(tool)
    if not path:
        sys.exit(77)
    return path


def llvm_tool(name):
    path = Path(mc).with_name(Path(mc).name.replace('llvm-mc', name)) if mc else None
    return str(path) if path and path.is_file() else find(name)


def programs(inputs):
    reference = find('x86_64-w64-mingw32-ld')
    readobj = llvm_tool('llvm-readobj')
    for tool, name in [(ld, 'cross.exe'), (reference, 'gnu.exe')]:
        run(tool, '-m', 'i386pep', '--gc-sections', '--no-insert-timestamp', '-o', name, *inputs)
        yield run(readobj, '--file-headers', '--sections', '--coff-imports', '--coff-basereloc', name)


def mixed_imports():
    assemble('mixed', '''
.text
.globl mainCRTStartup
mainCRTStartup:
    subq $40, %rsp
    leaq greeting(%rip), %rcx
    call puts
    xorl %ecx, %ecx
    call *__imp_ExitProcess(%rip)
.section .rdata,"dr"
greeting: .asciz "linked"
''')
    for tool, dll, symbol, lib in [(llvm_tool('llvm-dlltool'), 'KERNEL32', 'ExitProcess', 'one.lib'),
                                   (find('x86_64-w64-mingw32-dlltool'), 'msvcrt', 'puts', 'two.a')]:
        (root / 'stub.def').write_text(f'LIBRARY {dll}.dll\nEXPORTS\n {symbol}\n')
        run(tool, '-m', 'i386:x86-64', '-d', 'stub.def', '-l', lib)
    (root / 'start.a').unlink(missing_ok=True)
    run(llvm_tool('llvm-ar'), 'rcs', 'start.a', 'mixed.o')
    run(ld, '--gc-sections', 'start.a', 'one.lib', 'two.a', '-o', 'archive.exe')
    for report in programs(['mixed.o', 'one.lib', 'two.a']):
        assert 'Machine: IMAGE_FILE_MACHINE_AMD64' in report and 'Magic: 0x20B' in report
        assert sorted(re.findall(r'^  Name: (.*\.dll)$', report, re.M)) == ['KERNEL32.dll', 'msvcrt.dll']
        assert sorted(re.findall(r'^  Symbol: (\w+)', report, re.M)) == ['ExitProcess', 'puts']
    assert (root / 'archive.exe').read_bytes() == (root / 'cross.exe').read_bytes()
    _, opt, parts = image('cross.exe')
    assert struct.unpack_from('<II', opt, 120) == (parts['.idata'][0], 60)
    assert parts['.idata'][1][40:60] == bytes(20)
    assert struct.unpack_from('<I', opt, 212) == (32,)


def runtime():
    wine = find('wine')
    gcc = find('x86_64-w64-mingw32-gcc')
    names = ['crt2.o', 'crtbegin.o', 'libmingw32.a', 'libgcc.a', 'libmoldname.a', 'libmingwex.a',
             'libmsvcrt.a', 'libkernel32.a', 'crtend.o']
    files = [run(gcc, '-print-file-name=' + name).strip() for name in names]
    if not all(Path(f).is_file() for f in files):
        sys.exit(77)
    (root / 'program.x').write_text('''
[[abi("ms_abi")]] global i32 puts(in const u8 *s);
[[constructor(120)]] static void first() { puts("first"); }
[[constructor]] static void second() { puts("second"); }
[[destructor]] static void last() { puts("last"); }
[[abi("ms_abi")]] global i32 main() { puts("main"); return 0; }
''')
    run(cc, '-target', target, '-O2', '-c', '-funwind-tables', '-ffunction-sections', 'program.x', '-o', 'program.o')
    for report in programs([*files[:2], 'program.o', '--start-group', *files[2:-1], '--end-group', files[-1]]):
        assert 'TLSTableSize: 0x28' in report and 'Type: DIR64' in report
    # Cross can supply the TLS directory itself for a program without a CRT.
    (root / 'tls.x').write_text('''
[[thread_local]] global u32 count = 42u32;
[[abi("ms_abi")]] global void ExitProcess(in u32 status);
[[abi("ms_abi")]] global void boot() { ExitProcess(count - 42u32); }
''')
    run(cc, '-target', target, '-O2', '-c', 'tls.x', '-o', 'tls.o')
    run(ld, '-e', 'boot', '--gc-sections', 'tls.o', files[names.index('libkernel32.a')], '-o', 'tls.exe')
    _, opt, parts = image('tls.exe')
    assert struct.unpack_from('<II', opt, 184) == (parts['.rdata'][0], 40)
    assert parts['.tls'][1] == struct.pack('<I', 42)
    with tempfile.TemporaryDirectory(dir=root) as prefix:
        env = dict(os.environ, WINEDEBUG='-all')
        env.setdefault('WINEPREFIX', prefix)
        run(wine, 'tls.exe', env=env)
        for name in ['cross.exe', 'gnu.exe']:
            assert run(wine, name, env=env).splitlines() == ['first', 'second', 'main', 'last']


if family == 'format':
    check_format()
elif family == 'imports':
    mixed_imports()
else:
    runtime()
