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
    assert not re.search(r'\t(?:l[bdhw]|s[bdhw]|l[ds]c1|s[ds]c1)\w*\t', body), body
    assert re.search(r'\.frame\s+\$(?:sp|29),0,', body), body


def selection(path, name, *flags):
    result = subprocess.run([cc, '-S', '-O2', '-target', 'mips-unknown-elf',
                             '-march=vr4300', '-mabi=o32', *flags,
                             '--print-machine-after=selection', path, '-o', '-'],
                            capture_output=True, text=True, check=True)
    return result.stderr.split('function ' + name + '\n', 1)[1].split('\nfunction ', 1)[0]


# An o32 double after an integer argument arrives in two GPRs. Both
# FPR writes are selected, including the dependency on the low half.
for cpu in ('r3000', 'mips32r2'):
    selected = subprocess.run(
        [cc, '-S', '-O2', '-target', 'mips-unknown-elf', '-march=' + cpu,
         '-mabi=o32', '--print-machine-after=bundle-fixed-delay-slots',
         source, '-o', '-'], capture_output=True, text=True, check=True)
    body = selected.stderr.split('function x_double\n', 1)[1].split('\nfunction ', 1)[0]
    assert 'mips.mtc1 ' in body and 'mips.mtc1.high ' in body, body
    assert not re.search(r'i64\(\$f\d+\) = mips[.]freinterpret [^\n]+,', body), body


# A forwarded hidden result passes the captured pointer and returns it in v0.
forwarded = selection(source, 'x_forward_hidden')
assert 'copy uses($a0:i32)' in forwarded, forwarded
assert re.search(r'call @c_hidden, .*uses\(\$a0:i32, \$a1:i32\)', forwarded), forwarded
assert 'return $v0:i32' in forwarded, forwarded


# Vector carriers do not turn lane addition into a scalar GPR add.
lane_add = output / 'lane_add.x'
lane_add.write_text('typedef u32 v2u [[vector_size(8)]];\n'
                    '[[abi("mips_ref_callee")]] global v2u add(v2u a, v2u b) { return a + b; }\n')
result = subprocess.run([cc, '-S', '-O2', '-mprofile=vr4300-o32',
                         '--model=' + str(pathlib.Path(model).with_name('record_transport.y')),
                         lane_add, '-o', '-'], capture_output=True, text=True)
assert not result.returncode, result.stderr
assert len(re.findall(r'\baddu\b', result.stdout)) >= 2, result.stdout


fixtures = pathlib.Path(source).parent
variadic = selection(fixtures / 'register_transport_gcc.x', 'x_varargs')
for index in range(4):
    assert f'mips.incoming.store $a{index}:i32, {4 * index}:u32' in variadic, variadic
assert 'mips.incoming.address' in variadic, variadic
shadow = selection(fixtures / 'variadic_shadow.x', 'test_entry', '--model=' + str(fixtures / 'variadic_count.xm'))
inputs = re.search(r'call @observe_shadow, .*?uses\(([^)]*)\)', shadow).group(1)
assert set(inputs.split(', ')) == {f'${reg}:i32' for reg in ['f12', 'a0', 'a1', 't3', 'v1']}, shadow


# This model carries the double in successive GPRs starting at a1.
received = selection(model_source, 'word_parameter', '--model=' + model)
for reg in ['a0', 'a1', 'a2']:
    assert 'copy uses($' + reg + ':i32)' in received, received
stack = selection(pathlib.Path(source).with_name('frame_offsets.x'), 'measured')
assert 'mips.incoming.load' in stack, stack

results = selection(model_source, 'use_word_result', '--model=' + model)
call, captures = results.split(' = call @word_result', 1)
assert call.endswith('$v1:i32, $v0:i32'), results
assert 'copy uses($v1:i32)' in captures and 'copy uses($v0:i32)' in captures, results


# A mixed scalar result is captured before the dynamic call frame closes.
mixed = selection(model_source, 'read_mixed', '--model=' + model)
before, after = mixed.split(' = call @mixed_result', 1)
assert before.endswith('$t0:i32'), mixed
capture, _ = after.split('mips.outgoing.frame.close', 1)
assert 'copy uses($t0:i32)' in capture and 'mips.outgoing.load' in capture, mixed

def check_word_join(body):
    # The low and high words can shift in either order before the join.
    shifts = re.findall(r'\t(dsll32|dsrl32)\t', body.split('\tor\t', 1)[0])
    assert sorted(shifts) == ['dsll32', 'dsll32', 'dsrl32'], body
    assert re.search(r'\tor\t.*\n\tdmtc1\t', body), body


# The sixth register takes one word of the doubleword and its other word
# goes on the stack. The seventh argument uses the incoming first register.
split = selection(model_source, 'relay_split', '--model=' + model)
before = split.split(' = call @weigh_split', 1)[0]
stores = [m.start() for m in re.finditer('mips.outgoing.store', before)]
writes = [m.start() for m in re.finditer(r'\$[at][0-9]:i32 = copy', before)]
assert len(stores) == 2 and writes and max(stores) < min(writes), split
assert '$t5:i32 = copy' in before, split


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
            check_word_join(body)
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
        # An unused incoming stack argument needs no memory access.
        assert len(re.findall(r'\tlw\t', function(custom, 'last_stack_word'))) == 1
        padded = compile_source(cpu + '-' + endian + '-padded', model_source,
                                 flags + ['-mabi=x32', '--model=' + model])
        no_memory(function(padded, 'send_padded'))
        assert '\tdsrl\t' not in function(padded, 'send_padded')
        if cpu == 'vr4300':
            body = function(custom, 'send_packed')
            assert '\tdsrl32\t' in body, body
            body = function(custom, 'use_word_result').split('\tjal\tword_result', 1)[1]
            check_word_join(body)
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

# A custom ABI puts a three-byte stack argument in the low bytes of its
# word. It has six integer argument registers, so the seventh value spills.
short_stack = output / 'short_stack.x'
short_stack.write_text('struct three { u8 first; u8 middle; u8 last; };\n'
                       '[[abi("word_carriers")]]\n'
                       'global u8 last_byte(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, struct three r) {\n'
                       '    return r.last;\n'
                       '}\n')
for arch, offset in [('mips', 3), ('mipsel', 2)]:
    assembly = compile_source(arch + '-short-stack', short_stack,
                              ['-target', arch + '-unknown-elf', '-march=vr4300',
                               '--model=' + model])
    body = function(assembly, 'last_byte')
    assert re.search(r'\tlbu\t[^,]+,' + str(offset) + r'\(\$sp\)', body), body
