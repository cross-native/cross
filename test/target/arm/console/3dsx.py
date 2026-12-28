# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Load a 3DSX and wrap the relocated pages in a minimal ARM ELF for QEMU."""
import struct
import subprocess

from console import assemble, build, call, cc, emulator, expected, ld, out, start


def load(file, base):
    head = struct.unpack_from("<4sHH6I", file)
    assert head[:5] == (b"3DSX", 32, 8, 0, 0)
    text, ro, data, zero = head[5:]
    assert text and ro and data > zero >= 16384
    assert (text | ro | data | zero) & 4095 == 0
    sizes = [text, ro, data]
    counts = struct.unpack_from("<6I", file, 32)
    assert all(counts)
    pos = 56 + sum(sizes) - zero
    image = bytearray(file[56:pos]) + bytearray(zero)
    assert len(image) == sum(sizes)
    patched = set()
    pairs = []
    for table, count in enumerate(counts):
        segment, relative = divmod(table, 2)
        current = sum(sizes[:segment])
        end = current + sizes[segment]
        for _ in range(count):
            skip, patch = struct.unpack_from("<HH", file, pos)
            pairs.append((skip, patch))
            pos += 4
            current += 4 * skip
            assert current + 4 * patch <= end
            for _ in range(patch):
                assert current not in patched
                patched.add(current)
                word, = struct.unpack_from("<I", image, current)
                subtype, offset = divmod(word, 1 << 28)
                assert offset <= len(image) and subtype <= relative
                value = base + offset
                if relative:
                    value -= base + current
                struct.pack_into("<I", image, current, value & (0x7fffffff if subtype else 0xffffffff))
                current += 4
    assert pos == len(file)
    assert (65535, 0) in pairs and any(n >= 2 for _, n in pairs)
    # Known words at the start of the read-only and writable segments.
    for address in [text, text + ro]:
        assert struct.unpack_from("<IIi", image, address) == (base, base + 4, -address - 8)
    assert image[-zero:] == bytes(zero)

    ident = b"\x7fELF\x01\x01\x01"
    elf = struct.pack("<16sHH5I6H", ident, 2, 40, 1, base, 52, 0, 0x05000000, 52, 32, 3, 0, 0, 0)
    start_at = 0
    for length, flags in zip(sizes, [5, 4, 6]):
        address = base + start_at
        elf += struct.pack("<8I", 1, 4096 + start_at, address, address, length, length, flags, 4096)
        start_at += length
    return elf.ljust(4096, b"\0") + image


profile = "n3ds"
assert "n3ds  target: armv6k-none-eabi  abi: x " in call(cc, "--print-profiles").stdout
assemble("entry", start("Nintendo 3DS"), "armv6k-none-eabi")
build(profile, ".text.fast", ".data.extra", ".bss.extra", main_mode=["-mthumb"])
(out / "fp.x").write_text('[[abi("aapcs_vfp")]] global f64 twice(f64 x) { return x + x; }\n')
call(cc, "-mprofile=n3ds", "-O2", "-c", "fp.x", "-o", "fp.o")
assemble("exit", f"""
        .arm
        .text
        .global run
run:    mov r0, #0
        ldr r1, =0x3ff00000
        vmov d0, r0, r1
        bl twice
        vmov r0, r1, d0
        cmp r1, #0x40000000
        bne bad
        bl compute
        ldr r1, =field
        ldr r2, [r1]
        ldr r3, [r1, r2]
        cmp r0, r3
        beq done
bad:    mov r0, #1
done:   mov r7, #1
        svc #0
        .ltorg
field:  .word reference - .
        .section .rodata,"a",%progbits
        .word _start, _start+4, _start - .
reference: .word {expected()}
        .data
        .word _start, _start+4, _start - .
        .space 0x40000
        .word _start
""", "armv6k-none-eabi")
call(ld, "--oformat=3dsx", "entry.o", "exit.o", "main.o", "fast.o", "fp.o", "-o", "test.3dsx")
for address in [0x100000, 0x7310000]:
    elf = load((out / "test.3dsx").read_bytes(), address)
    if emulator:
        path = out / "loaded"
        path.write_bytes(elf)
        path.chmod(0o755)
        result = subprocess.run([emulator, "-cpu", "arm11mpcore", path], cwd=out, timeout=10)
        assert result.returncode == expected() & 255, result

# The GOT slot and an interworking veneer's literal move with the
# explicit pointer. All three must preserve the Thumb bit.
assemble("pointers", """
        .global _start
        .arm
_start: b next
        .word next(got)
        .word next
        .section .text.thumb,"ax",%progbits
        .thumb
        .thumb_func
next:   bx lr
""")
script = """
format 32words() {
    fixups entries [[from(image)]];
    relocations moves [[from(image)]];
    assert(entries.count == 3 && moves.count == 3, "missing moving word");
    records(entries) { u32le(address); u32le(target); }
    sections(image);
    fill16be(2, 0x1234);
    patch16le(.p - 2, 0x5678);
}
image test [[format(32words)]] (.v = 0x1000) {
    code { *(.text .text.*) };
    [[align(4)]] slots { *(.got) };
}
"""
(out / "table.ld").write_text(script)
call(ld, "-T", "table.ld", "pointers.o", "-o", "table.bin")
data = (out / "table.bin").read_bytes()
assert data[-4:] == bytes.fromhex("12347856")
entries = list(struct.iter_unpack("<II", data[:24]))
assert len(set(at for at, _ in entries)) == 3
for at, pointer in entries:
    assert pointer == 0x100d
    assert struct.unpack_from("<I", data, 24 + at - 0x1000) == (pointer,)
(out / "table.ld").write_text(script.replace(".p - 2", ".p - 1"))
assert "outside the preceding output" in call(ld, "-T", "table.ld", "pointers.o", "-o", "bad", fail=True).stderr

# An image with only code has empty streams. A misaligned address
# field cannot be expressed as a skip in words.
assemble("tiny", ".global _start\n_start: bx lr\n")
call(ld, "--oformat=3dsx", "tiny.o", "-o", "tiny.3dsx")
tiny = (out / "tiny.3dsx").read_bytes()
assert len(tiny) == 56 + 4096 and tiny[20:56] == bytes(36)
# A contiguous run one word longer than the largest patch count.
assemble("many", ".data\n.rept 65536\n.word _start + 4\n.endr\n")
call(ld, "--oformat=3dsx", "tiny.o", "many.o", "-o", "many.3dsx")
many = (out / "many.3dsx").read_bytes()
assert struct.unpack_from("<6I", many, 32) == (0, 0, 0, 0, 2, 0)
assert struct.unpack_from("<4H", many, len(many) - 8) == (0, 65535, 0, 1)
assemble("unaligned", ".data\n.byte 1\n.word _start\n")
bad = call(ld, "--oformat=3dsx", "tiny.o", "unaligned.o", "-o", "bad", fail=True)
assert "invalid 3DSX address field" in bad.stderr

if not emulator:
    print("3DSX parser passed, skipping QEMU execution")
    raise SystemExit(77)
