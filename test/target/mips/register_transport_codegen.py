# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Register transport must not materialize a local record's memory image."""
import pathlib
import re
import subprocess
import sys

cc, source, model_source, model, output = sys.argv[1:]
output = pathlib.Path(output)
output.mkdir(parents=True, exist_ok=True)


def compile_source(name, path, flags):
    result = subprocess.run([cc, '-S', '-O2', *flags, path, '-o', '-'],
                            capture_output=True, text=True)
    assert result.returncode == 0, result.stderr
    (output / (name + '.s')).write_text(result.stdout)
    return result.stdout


def function(assembly, name):
    return assembly.split(name + ':\n', 1)[1].split('.end ' + name, 1)[0]


def no_memory(body):
    assert not re.search(r'\t(?:l[bdhwu]|s[bdhw]|l[ds]c1|s[ds]c1)\w*\t', body), body
    assert re.search(r'\.frame\s+\$(?:sp|29),0,', body), body


for endian, arch in [('big', 'mips'), ('little', 'mipsel')]:
    for cpu in ['vr4300', 'r3000', 'mips32r2']:
        flags = ['-target', arch + '-unknown-elf', '-march=' + cpu, '-mabi=o32']
        assembly = compile_source(cpu + '-' + endian, source, flags)
        for name in ['send_words', 'send_singles', 'send_bytes', 'send_short', 'send_nested']:
            no_memory(function(assembly, name))
        stored = function(assembly, 'send_stored').split('\tjal\tc_tag', 1)[0]
        assert not re.search(r'\t(?:lw|ld)\t', stored), stored
        body = function(assembly, 'send_partial')
        assert len(re.findall(r'\tsw\t', body)) == 2, body  # ra and one outgoing word
        body = function(assembly, 'send_double')
        if cpu == 'vr4300':
            no_memory(body)
            assert re.search(r'\tdsll32\t.*\n\tdsll32\t.*\n\tdsrl32\t.*\n\tor\t.*\n\tdmtc1\t', body), body
        elif cpu == 'mips32r2':
            assert '\tmtc1\t' in body and '\tmthc1\t' in body, body
        else:
            assert len(re.findall(r'\tmtc1\t', body)) >= 2 and '\tdmtc1\t' not in body, body
        assert '\tsw\t' in function(assembly, 'send_addressed')
        assert '\tsw\t' in function(assembly, 'send_volatile')
        assert '\tlw\t' in function(assembly, 'send_memory')
        byte_source = str(pathlib.Path(source).with_name('byte_carrier.x'))
        byte_carrier = compile_source(cpu + '-' + endian + '-byte-carrier', byte_source,
                                      flags + ['-mabi=eabi32'])
        no_memory(function(byte_carrier, 'send_three'))
        no_memory(function(byte_carrier, 'x_three'))
        fallback = compile_source(cpu + '-' + endian + '-no-sra', source, flags + ['-fno-tree-sra'])
        assert '\tsw\t' in function(fallback, 'send_words')
        custom = compile_source(cpu + '-' + endian + '-model', model_source,
                                flags + ['--model=' + model])
        padded = compile_source(cpu + '-' + endian + '-padded', model_source,
                                 flags + ['-mabi=x32', '--model=' + model])
        no_memory(function(padded, 'send_padded'))
        assert '\tdsrl\t' not in function(padded, 'send_padded')
        if cpu == 'vr4300':
            body = function(custom, 'send_packed')
            assert '\tdsrl32\t' in body, body
            body = function(custom, 'use_word_result').split('\tjal\tword_result', 1)[1]
            assert re.search(r'\tdsll32\t.*\n\tdsll32\t.*\n\tdsrl32\t.*\n\tor\t.*\n\tdmtc1\t', body), body
    for abi in ['n64', 'x64', 'x32']:
        target = arch if abi == 'x32' else ('mips64' if endian == 'big' else 'mips64el')
        flags = ['-target', target + '-unknown-elf', '-march=mips64', '-mabi=' + abi]
        assembly = compile_source(abi + '-' + endian, source, flags)
        if abi == 'n64':
            body = function(assembly, 'send_partial_wide')
            assert len(re.findall(r'\tsd\t', body)) == 2, body  # ra and one outgoing doubleword
        for name in ['send_words', 'send_bytes', 'send_short', 'send_nested']:
            no_memory(function(assembly, name))
print('register transport codegen passed')
