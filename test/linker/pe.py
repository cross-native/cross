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


def run(*args, fail=None, env=None, status=0):
    result = subprocess.run(args, cwd=root, text=True, capture_output=True, env=env, timeout=180)
    if fail:
        assert result.returncode and fail in result.stderr, (args, result.stderr)
    else:
        assert result.returncode == status, (args, result.returncode, result.stdout, result.stderr)
    return result.stdout


def assemble(name, source, triple=target):
    (root / (name + '.s')).write_text(source)
    run(assembler, '-target', triple, name + '.s', '-o', name + '.o')


def image(name):
    data = (root / name).read_bytes()
    nt, = struct.unpack_from('<I', data, 60)
    assert data[:2] == b'MZ' and data[nt:nt + 4] == b'PE\0\0'
    machine, count, timestamp, symbols, entries, length, flags = struct.unpack_from('<HHIIIHH', data, nt + 4)
    assert (machine, timestamp, length) == (0x8664, 0, 240)
    strings = symbols + 18 * entries
    if symbols:
        assert strings + struct.unpack_from('<I', data, strings)[0] == len(data)
    good = bytearray(data)
    checksum, = struct.unpack_from('<I', good, nt + 88)
    good[nt + 88:nt + 92] = bytes(4)
    total = sum(good[::2]) + 256 * sum(good[1::2])
    assert checksum == len(data) + ((total - 1) % 65535 + 1)
    opt = data[nt + 24:nt + 24 + length]
    assert struct.unpack_from('<H', opt) == (0x20b,)
    assert struct.unpack_from('<II', opt, 104) == (0, 16)
    parts = {}
    end, raw = 4096, struct.unpack_from('<I', opt, 60)[0]
    for i in range(count):
        at = nt + 24 + length + i * 40
        label, size, address, length_on_disk, offset = struct.unpack_from('<8sIIII', data, at)
        label = label.rstrip(b'\0').decode()
        if label.startswith('/'):
            label = data[strings + int(label[1:]):].split(b'\0', 1)[0].decode()
        assert address == end and size and label not in parts
        end += (size + 4095) & ~4095
        assert offset == (raw if length_on_disk else 0)
        if offset:
            assert length_on_disk == (size + 511) & ~511
            raw += length_on_disk
            assert not any(data[offset + size:raw])
        attributes, = struct.unpack_from('<I', data, at + 36)
        parts[label] = (address, data[offset:offset + size] if offset else b'', attributes)
    assert raw == (symbols or len(data)) and struct.unpack_from('<I', opt, 56) == (end,)
    return flags, opt, parts


def check_format():
    assemble('visibility', '.text\n.globl f,g\n.default f\n.hidden g\nf: ret\ng: ret\n')
    obj = (root / 'visibility.o').read_bytes()
    assert b'-export:"f"' in obj and b'-exclude-symbols:"g"' in obj
    (root / 'visibility.x').write_text("""
[[visibility("default")]] global i32 shown() { return 1; }
[[visibility("default")]] global i32 value = 2;
[[visibility("hidden")]] global i32 private_value = 3;
global i32 ordinary = 4;
""")
    run(cc, '-target', target, '-c', 'visibility.x', '-o', 'visible.o')
    obj = (root / 'visible.o').read_bytes()
    assert b'-export:"shown"' in obj and b'-export:"value",data' in obj
    assert b'-exclude-symbols:"private_value"' in obj and b'-export:"ordinary"' not in obj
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
    run(ld, '-r', 'start.o', '-o', 'start-r.o')
    run(ld, *args[:-1], 'start-r.o', '-o', 'relocatable.exe')
    assert image('relocatable.exe')[2] == image('default.exe')[2]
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
    link(custom.replace('.code', 'long_name'))
    assert 'long_name' in image('tool.exe')[2]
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


def tls():
    wine = find('wine')
    kernel = run(find('x86_64-w64-mingw32-gcc'), '-print-file-name=libkernel32.a').strip()
    if not Path(kernel).is_file():
        sys.exit(77)
    (root / 'first.x').write_text('''
[[thread_local]] global u32 first = 17u32;
global u32 exchange(in u32 next) {
    u32 old = first;
    first = next;
    return old;
}
''')
    (root / 'second.x').write_text('''
[[thread_local]] global u32 second = 29u32;
global u32 exchange(in u32 next);
typedef u32 (*Worker)(in uptr) [[abi("ms_abi")]];
[[abi("ms_abi")]] global uptr CreateThread(in uptr security, in uptr size,
    in Worker start, in uptr arg, in u32 flags, in uptr id);
[[abi("ms_abi")]] global u32 WaitForSingleObject(in uptr handle, in u32 timeout);
[[abi("ms_abi")]] global u32 GetExitCodeThread(in uptr handle, in u32 *code);
[[abi("ms_abi")]] global void ExitProcess(in u32 status);

static volatile u32 attached = 0u32;
[[abi("ms_abi")]] global void notify(in uptr module, in u32 reason, in uptr reserved) {
    if (reason == 1u32 || reason == 2u32) attached |= reason;
}
[[abi("ms_abi")]] static u32 worker(in uptr arg) {
    if (exchange(31u32) != 17u32 || second != 29u32) return 1u32;
    second = 41u32;
    return exchange(0u32) == 31u32 && second == 41u32 ? 0u32 : 2u32;
}
[[abi("ms_abi")]] global i32 main() {
    if (exchange(53u32) != 17u32 || second != 29u32) return 10;
    second = 67u32;
    uptr thread = CreateThread(0uptr, 0uptr, &worker, 0uptr, 0u32, 0uptr);
    if (!thread || WaitForSingleObject(thread, 10000u32)) return 11;
    u32 code = 0u32;
    if (!GetExitCodeThread(thread, &code) || code) return 12;
    if (exchange(0u32) != 53u32 || second != 67u32) return 13;
    return (i32)attached;
}
[[abi("ms_abi")]] global void boot() { ExitProcess((u32)main()); }
''')
    # One translation unit may supply just the index alongside its TLS data.
    (root / 'index.x').write_text((root / 'first.x').read_text() + 'global u32 _tls_index = 99u32;\n')
    for unit, flags in [('first', []), ('index', []), ('second', ['-fdata-sections'])]:
        run(cc, '-target', target, '-O2', '-ffunction-sections', *flags, '-c', unit + '.x', '-o', unit + '.o')

    # Give the runtime directory and index nonzero offsets. The callback
    # array starts just past the leading null and ends at the trailing null.
    assemble('provider', '''
.section .tls,"dw"
.globl _tls_start
_tls_start: .long 1
.section .tls$ZZZ,"dw"
.globl _tls_end
_tls_end: .long 2
.section .tls$late,"dw"
.long 3
.data
.long 0
.globl _tls_index
_tls_index: .long -1
.section .rdata,"dr"
.quad 0
.globl _tls_used
_tls_used:
.quad _tls_start, _tls_end, _tls_index, callbacks+8
.long 0, 0
.section .CRT$XLZ,"dr"
.quad 0
.section .CRT$XLA,"dr"
callbacks: .quad 0
''', 'x86_64-w64-mingw32')
    assemble('callback', '.section .CRT$XLB,"dr"\n.quad notify\n', 'x86_64-w64-mingw32')

    objects = ['first.o', 'second.o']
    with tempfile.TemporaryDirectory(dir=root) as prefix:
        env = dict(os.environ, WINEDEBUG='-all')
        env.setdefault('WINEPREFIX', prefix)
        for name, inputs in [('default', objects), ('index', ['second.o', 'index.o']),
                             ('runtime', [*objects, 'provider.o']),
                             ('callback', ['provider.o', 'callback.o', *objects])]:
            exe = name + '.exe'
            run(ld, '-e', 'boot', '--gc-sections', *inputs, kernel, '-Map', name + '.map', '-o', exe)
            symbols = {key: int(value, 16) for value, key in re.findall(
                r'^\s+(0x[0-9a-f]+)\s+(_tls_\w+)$', (root / (name + '.map')).read_text(), re.M)}
            _, opt, parts = image(exe)
            base, = struct.unpack_from('<Q', opt, 24)
            rdata, data, _ = parts['.rdata']
            template, raw, _ = parts['.tls']
            offset = 8 if 'provider.o' in inputs else 0
            assert struct.unpack_from('<II', opt, 184) == (rdata + offset, 40)
            begin, end, index, callbacks = struct.unpack_from('<4Q', data, offset)
            assert symbols == {'_tls_used': base + rdata + offset, '_tls_start': begin,
                               '_tls_end': end, '_tls_index': index}
            assert begin == base + template
            if 'provider.o' not in inputs:
                assert raw == struct.pack('<II', 17, 29) and end == begin + 8
                assert callbacks == 0
                if name == 'index':
                    assert index == base + parts['.data'][0]
            else:
                assert raw == struct.pack('<5I', 1, 17, 29, 3, 2) and end == begin + 16
                assert index == base + parts['.data'][0] + 4
                assert callbacks == base + parts['.CRT'][0] + 8
            # Successful runs return the observed process/thread attach bits.
            run(wine, exe, env=env, status=3 if name == 'callback' else 0)


def debug():
    gcc = find('x86_64-w64-mingw32-gcc')
    reference = find('x86_64-w64-mingw32-ld')
    verify = llvm_tool('llvm-dwarfdump')
    gdb = find('gdb-multiarch')
    (root / 'sample.x').write_text("""global i32 cross_function(in i32 arg) {
    i32 result = arg + 3;
    return result;
}
""")
    (root / 'example.c').write_text("""int cross_function(int);
int mainCRTStartup(void) {
    int local = 5;
    return cross_function(local);
}
""")
    run(cc, '-target', target, '-g', '-c', 'sample.x', '-o', 'sample.o')
    run(gcc, '-g', '-c', 'example.c', '-o', 'example.o')
    run(ld, '-r', 'sample.o', 'example.o', '-o', 'combined.o')
    for tool, name in [(ld, 'cross.exe'), (reference, 'gnu.exe'), (ld, 'combined.exe')]:
        objects = ['combined.o'] if name == 'combined.exe' else ['sample.o', 'example.o']
        run(tool, '-e', 'mainCRTStartup', *objects, '-o', name)
        run(verify, '--verify', name)
        for symbol, source, local in [('mainCRTStartup', 'example.c', 'local'),
                                      ('cross_function', 'sample.x', 'result')]:
            info = run(gdb, '-nx', '-batch', name, '-ex', 'info line ' + symbol,
                       '-ex', 'ptype ' + symbol, '-ex', 'info scope ' + symbol)
            assert source in info and 'type =' in info and 'Symbol ' + local in info, info
    for flags, symbols, debug_info in [([], True, True), (['-S'], True, False),
                                        (['-s'], False, False)]:
        run(ld, *flags, '--gc-sections', 'sample.o', 'example.o', '-o', 'stripped.exe')
        _, opt, parts = image('stripped.exe')
        assert ('.debug_info' in parts) == debug_info
        if debug_info:
            assert all(flags & 0x02000000 for key, (_, _, flags) in parts.items()
                       if key.startswith('.debug_'))
        report = run(llvm_tool('llvm-readobj'), '--symbols', 'stripped.exe')
        for label in ['Name: cross_function', 'ComplexType: Function', 'StorageClass: File']:
            assert (label in report) == symbols, label


def exports():
    gcc = find('x86_64-w64-mingw32-gcc')
    reference = find('x86_64-w64-mingw32-ld')
    read = llvm_tool('llvm-readobj')
    assemble('start', '''
.text
.globl DllMainCRTStartup, alpha, beta, delta
DllMainCRTStartup: movl $1, %eax
ret
alpha: ret
beta: ret
delta: ret
.data
.globl state
state: .long 12
''')

    def public(name):
        text = run(read, '--coff-exports', name)
        return [(int(n), s) for n, s in re.findall(r'Ordinal: (\d+)\n  Name: (.*)', text)]

    (root / 'api.def').write_text('''LIBRARY sample.dll
EXPORTS
    other=beta @9 NONAME
    renamed=alpha @3
    state DATA
    redirect=KERNEL32.GetCurrentProcessId
    delta PRIVATE
''')
    for i, opts in enumerate([[], ['api.def'], ['--exclude-symbols=alpha,beta'],
                               ['--exclude-all-symbols'], ['--export-all-symbols', 'api.def']]):
        for tool, name in [(ld, 'mine.dll'), (reference, 'ref.dll')]:
            run(tool, '-shared', '--gc-sections', 'start.o', *opts, '-o', name)
        assert public('mine.dll') == public('ref.dll'), (i, public('mine.dll'), public('ref.dll'))
        flags, opt, parts = image('mine.dll')
        assert flags & 0x2000 and struct.unpack_from('<I', opt, 16)[0] == parts['.text'][0]
        ref = (root / 'ref.dll').read_bytes()
        at = struct.unpack_from('<I', ref, 60)[0] + 48
        assert opt[24:32] == ref[at:at + 8]
    # No startup object or other reference to extract the archive member.
    (root / 'api.a').unlink(missing_ok=True)
    run(llvm_tool('llvm-ar'), 'rcs', 'api.a', 'start.o')
    for tool, name in [(ld, 'mine.dll'), (reference, 'ref.dll')]:
        run(tool, '-shared', '-e', '0', 'api.def', 'api.a', '-o', name)
    assert public('mine.dll') == public('ref.dll')
    (root / 'forward.ld').write_text('''
exports redirects [[where(length(forwarder))]];
image plain (.v = 0x400000) { code { *(.text) }; vars { *(.data) }; }
output list { records(redirects) { text(name); u8(0); text(forwarder); } }
''')
    run(ld, '-T', 'forward.ld', 'api.def', 'start.o', '-o', 'list=forward.bin')
    assert (root / 'forward.bin').read_bytes() == b'redirect\0KERNEL32.GetCurrentProcessId'
    assemble('select', '.default beta\n.hidden alpha\n')
    run(ld, '-shared', 'start.o', 'select.o', '-o', 'mine.dll')
    assert public('mine.dll') == [(1, 'beta')]
    run(ld, '-shared', 'start.o', 'select.o', '--export-all-symbols', '-o', 'mine.dll')
    run(reference, '-shared', 'start.o', '--exclude-symbols=alpha', '-o', 'ref.dll')
    assert public('mine.dll') == public('ref.dll')
    for kind in ['protected', 'internal']:
        (root / 'bad.s').write_text(f'.{kind} alpha\n')
        run(assembler, '-target', target, 'bad.s', '-o', 'bad.o', fail='not supported')
    # Check the same automatic exclusions with the MinGW startup and libraries.
    (root / 'plain.c').write_text('int ordinary(void) { return 1; }\n')
    run(gcc, '-c', 'plain.c')
    for tool, name in [(ld, 'mine.dll'), (reference, 'ref.dll')]:
        link_windows(gcc, tool, name, 'plain.o', dll=True)
    assert public('mine.dll') == public('ref.dll'), (public('mine.dll'), public('ref.dll'))
    for flag in ['-dll', '--dll', '--shared']:
        run(ld, flag, 'api.def', 'start.o', '--out-implib', 'sample.lib', '--output-def=out.def',
            '-o', 'sample.dll')
        run(ld, flag, 'start.o', 'out.def', '-o', 'copy.dll')
        assert (root / 'sample.dll').read_bytes() == (root / 'copy.dll').read_bytes()
        lib = (root / 'sample.lib').read_bytes()
        assert b'__imp_state\0' in lib and b'__imp_delta\0' not in lib
    for line in ['bad =', 'missing', 'alpha @0', 'alpha @65536', 'alpha @xyz', 'alpha NONAME',
                 'alpha bogus', 'beta @3', 'beta', '"bad']:
        (root / 'bad.def').write_text('EXPORTS\n beta @3\n ' + line + '\n')
        run(ld, '-shared', 'start.o', 'bad.def', '-o', 'bad.dll', fail='bad.def:3')
    (root / 'api.c').write_text('''__declspec(dllexport) int visible = 8;
__declspec(dllexport) int get(void) { return visible; }
int other(void) { return 2; }
''')
    run(gcc, '-c', 'api.c', '-o', 'gcc.o')
    for tool, name in [(ld, 'mine.dll'), (reference, 'ref.dll')]:
        run(tool, '-shared', 'start.o', 'gcc.o', '-o', name)
    assert public('mine.dll') == public('ref.dll') == [(1, 'get'), (2, 'visible')]
    if clang := shutil.which('clang'):
        run(clang, '-target', target, '-c', 'api.c', '-o', 'clang.o')
        run(ld, '-shared', 'start.o', 'clang.o', '-o', 'clang.dll')
        assert public('clang.dll') == public('ref.dll')


def runtime_files(gcc, dll=False):
    names = ['dllcrt2.o' if dll else 'crt2.o', 'crtbegin.o', 'libmingw32.a', 'libgcc.a',
             'libmoldname.a', 'libmingwex.a', 'libmsvcrt.a', 'libkernel32.a', 'crtend.o']
    files = [run(gcc, '-print-file-name=' + name).strip() for name in names]
    if not all(Path(f).is_file() for f in files):
        sys.exit(77)
    return files


def link_windows(gcc, tool, output, *args, dll=False):
    files = runtime_files(gcc, dll)
    run(tool, *(['-shared'] if dll else []), '-o', output, *files[:2], *args,
        '--start-group', *files[2:-1], '--end-group', files[-1])


def wine_programs(names):
    wine = find('wine')
    with tempfile.TemporaryDirectory(dir=root) as prefix:
        env = dict(os.environ, WINEDEBUG='-all')
        env.setdefault('WINEPREFIX', prefix)
        # Share one Wine session, including first-run setup, across the checks.
        script = '@echo off\r\n' + ''.join(f'{name}\r\nif errorlevel 1 exit /b 1\r\n' for name in names)
        (root / 'run.cmd').write_bytes(script.encode())
        text = run(wine, 'cmd', '/c', 'run.cmd', env=env)
        assert text.splitlines() == ['ok'] * len(names), text


def dll():
    gcc = find('x86_64-w64-mingw32-gcc')
    reference = find('x86_64-w64-mingw32-ld')
    (root / 'math.x').write_text('''
[[visibility("default")]] global i32 number = 3;
[[thread_local]] global i32 extra = 7;
[[constructor]] static void setup() { number = 35; }
[[visibility("default"), abi("ms_abi")]] global i32 answer() { return number + extra; }
[[visibility("hidden")]] global i32 secret() { return 0; }
''')
    run(cc, '-target', target, '-O2', '-c', 'math.x', '-o', 'math.o')
    (root / 'api.def').write_text('EXPORTS\n by_number=answer @42 NONAME\n')
    link_windows(gcc, ld, 'math.dll', 'math.o', 'api.def', '--gc-sections', '--out-implib=libmath.dll.a',
                 dll=True)
    report = run(llvm_tool('llvm-readobj'), '--coff-exports', 'math.dll')
    assert 'answer' in report and 'number' in report and 'secret' not in report and 'Ordinal: 42' in report
    (root / 'main.c').write_text('''#include <stdio.h>
__declspec(dllimport) extern int number;
int answer(void);
int main(void) {
    if (number != 35 || answer() != 42) return 1;
    ++number;
    if (answer() != 43) return 2;
    puts("ok"); return 0;
}
''')
    (root / 'load.c').write_text('''#include <windows.h>
#include <stdio.h>
int main(void) {
    HMODULE lib = LoadLibraryA("math.dll");
    if (!lib) return 1;
    int (*p)(void) = (void *)GetProcAddress(lib, "answer");
    int (*q)(void) = (void *)GetProcAddress(lib, MAKEINTRESOURCEA(42));
    if (!p || !q || p() != 42 || q() != 42) return 2;
    puts("ok"); return 0;
}
''')
    (root / 'pointer.x').write_text('''i32 *__imp_number;
[[abi("ms_abi")]] global i32 read_number() { return *__imp_number; }
''')
    (root / 'ordinal.c').write_text('''#include <stdio.h>
int by_number(void), read_number(void);
int main(void) {
    if (read_number() != 35 || by_number() != 42) return 1;
    puts("ok"); return 0;
}
''')
    run(cc, '-target', target, '-O2', '-c', 'pointer.x', '-o', 'pointer.o')
    run(gcc, '-c', 'main.c', 'load.c', 'ordinal.c')
    link_windows(gcc, ld, 'ordinal.exe', 'ordinal.o', 'pointer.o', 'libmath.dll.a')
    link_windows(gcc, ld, 'client.exe', 'main.o', 'libmath.dll.a')
    link_windows(gcc, reference, 'gnu.exe', 'main.o', 'libmath.dll.a')
    link_windows(gcc, ld, 'load.exe', 'load.o')
    link_windows(gcc, reference, 'reverse.dll', 'math.o', '--out-implib=reverse.a', dll=True)
    link_windows(gcc, ld, 'reverse.exe', 'main.o', 'reverse.a')
    # Bootstrap the cyclic import from the advertised interface alone.
    (root / 'a.def').write_text('LIBRARY a.dll\nEXPORTS\n a\n leaf\n forwarded=b.b\n')
    (root / 'b.def').write_text('LIBRARY b.dll\nEXPORTS\n b\n')
    (root / 'a.c').write_text('''int b(void);
int leaf(void) { return 20; }
int a(void) { return b()+2; }
''')
    (root / 'b.c').write_text('''int leaf(void);
int (*p)(void) = leaf;
int b(void) { return p()*2; }
''')
    (root / 'cycle.c').write_text('''#include <stdio.h>
int a(void), forwarded(void);
int main(void) {
    if (a() != 42 || forwarded() != 40) return 1;
    puts("ok"); return 0;
}
''')
    run(gcc, '-c', 'a.c', 'b.c', 'cycle.c')
    run(find('x86_64-w64-mingw32-dlltool'), '-d', 'b.def', '-l', 'seed.a')
    base = '--image-base=0x183000000'
    link_windows(gcc, ld, 'a.dll', base, 'a.o', 'a.def', 'seed.a', '--out-implib=a.lib', dll=True)
    link_windows(gcc, ld, 'b.dll', base, 'b.o', 'b.def', 'a.lib', dll=True)
    link_windows(gcc, ld, 'cycle.exe', 'cycle.o', 'a.lib')
    link_windows(gcc, ld, 'direct.exe', 'main.o', 'math.dll')
    link_windows(gcc, ld, 'direct-gnu.exe', 'main.o', 'reverse.dll')
    link_windows(gcc, reference, 'direct-ref.exe', 'main.o', 'math.dll')
    # Remove one candidate at a time. An invalid lower-priority candidate
    # must not mask the preferred library.
    files = ['libprobe.dll.a', 'probe.lib', 'libprobe.a', 'probe.dll', 'libprobe.dll']
    for path in files:
        (root / path).write_bytes(b'invalid')
    for path in files:
        shutil.copyfile(root / ('math.dll' if path.endswith('.dll') else 'libmath.dll.a'), root / path)
        link_windows(gcc, ld, 'search.exe', 'main.o', '-L.', '-lprobe')
        report = run(llvm_tool('llvm-readobj'), '--coff-imports', 'search.exe')
        assert 'math.dll' in report
        (root / path).unlink()
    (root / 'broken.dll').write_bytes((root / 'math.dll').read_bytes()[:128])
    run(ld, 'broken.dll', 'main.o', fail='invalid AMD64 DLL')
    wine_programs(['client.exe', 'gnu.exe', 'load.exe', 'reverse.exe', 'cycle.exe',
                   'direct.exe', 'direct-gnu.exe', 'direct-ref.exe', 'search.exe', 'ordinal.exe'])


def auto_import():
    gcc = find('x86_64-w64-mingw32-gcc')
    reference = find('x86_64-w64-mingw32-ld')
    (root / 'data.c').write_text('__declspec(dllexport) int count = 41;\n')
    (root / 'read.c').write_text('''#include <stdio.h>
extern int count;
int main(void) {
    if (++count != 42) return 1;
    puts("ok"); return 0;
}
''')
    run(gcc, '-O2', '-c', 'read.c', 'data.c')
    link_windows(gcc, ld, 'data.dll', 'data.o', '--out-implib=data.lib', dll=True)
    link_windows(gcc, ld, 'read.exe', 'read.o', 'data.lib', '--gc-sections')
    link_windows(gcc, reference, 'ref.exe', 'read.o', 'data.dll')
    _, _, parts = image('read.exe')
    records = parts['.rdata$R'][1]
    zero, reserved, version, cell, dest, bits = struct.unpack('<6I', records)
    assert (zero, reserved, version, bits) == (0, 0, 1, 64)
    assert parts['.idata'][0] <= cell < parts['.idata'][0] + len(parts['.idata'][1])
    assert parts['.rdata'][0] <= dest < parts['.rdata'][0] + len(parts['.rdata'][1])
    assemble('narrow', '.section .rdata$.refptr.count,"dr"\n.long count\n')
    run(ld, 'narrow.o', 'data.lib', '-e', '0', fail='auto-import')
    programs = ['read.exe', 'ref.exe']
    if clang := shutil.which('clang'):
        (root / 'clang.c').write_text('''extern int puts(const char *);
extern int count;
int main(void) { if (++count != 42) return 1; puts("ok"); return 0; }
''')
        run(clang, '-target', target, '-c', 'clang.c')
        link_windows(gcc, ld, 'clang.exe', 'clang.o', 'data.dll')
        programs.append('clang.exe')
    wine_programs(programs)


def cpp():
    gcc = find('x86_64-w64-mingw32-g++')
    reference = find('x86_64-w64-mingw32-ld')
    (root / 'stream.cpp').write_text('''#include <iostream>
int main() { std::cout << "ok" << std::endl; }
''')
    run(gcc, '-c', 'stream.cpp')
    for name in ['libstdc++-6.dll', 'libgcc_s_seh-1.dll', 'libwinpthread-1.dll']:
        dll = Path(run(gcc, '-print-file-name=' + name).strip())
        if not dll.is_file():
            sys.exit(77)
        if dll.resolve() != (root / name).resolve():
            shutil.copyfile(dll, root / name)
    imports = [run(gcc, '-print-file-name=' + name).strip() for name in ['libstdc++.dll.a', 'libgcc_s.a']]
    if not all(Path(f).is_file() for f in imports):
        sys.exit(77)
    for tool, output in [(ld, 'stream.exe'), (reference, 'ref.exe')]:
        link_windows(gcc, tool, output, 'stream.o', *imports)
    run(ld, '-r', 'stream.o', '-o', 'stream-r.o')
    link_windows(gcc, ld, 'combined.exe', 'stream-r.o', *imports)
    wine_programs(['stream.exe', 'ref.exe', 'combined.exe'])


if family == 'auto':
    auto_import()
elif family == 'cpp':
    cpp()
elif family == 'exports':
    exports()
elif family == 'dll':
    dll()
elif family == 'debug':
    debug()
elif family == 'format':
    check_format()
elif family == 'imports':
    mixed_imports()
elif family == 'tls':
    tls()
else:
    runtime()
