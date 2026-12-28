# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""ARM target queries, ELF32 interchange, and executable A32 tests."""

import shutil
import struct
import subprocess
import sys
from pathlib import Path

from arm_forms import elf_section, run, section

case, assembler, linker, directory = sys.argv[1:]
out = Path(directory)
out.mkdir(exist_ok=True, parents=True)
target = "arm-none-eabi"


def reject(*args, message):
    result = subprocess.run(args, check=False, capture_output=True, text=True)
    assert result.returncode > 0 and message in result.stderr, (args, result)


def assemble(name, text, cpu="arm7tdmi", *flags):
    source = out / (name + ".s")
    source.write_text(".syntax unified\n.arm\n" + text)
    obj = source.with_suffix(".o")
    run(assembler, "-target", target, "-march=" + cpu, *flags, source, "-o", obj)
    return obj


def link(name, *args, ld=linker):
    dest = out / name
    run(ld, *args, "-o", dest)
    return dest


def diagnostics():
    bad = out / "bad.s"
    for cpu, text in [
        ("arm7tdmi", "blx r2"),
        ("arm11mpcore", "strexd r3,r2,r3,[r1]"),
        ("arm11mpcore", "strex r2,r0,[r2]"),
        ("arm946e-s", "ldrex r0,[r1]"),
        ("arm11mpcore", "movw r2,#1"),
        ("arm11mpcore", "vmov.f64 d0,#2.0"),
        ("cortex-a9", "udiv r1,r2,r3"),
        ("cortex-a9", "vadd.f64 d16,d0,d1"),
        ("cortex-a9", "add r2,r0,#0x123456"),
        ("cortex-a9", "dmbne ish"),
        ("cortex-a9", "ldr r2,[r3,#4096]"),
        ("arm7tdmi", "ldr r0,=label\n.space 4100\nlabel:"),
    ]:
        bad.write_text(text + "\n")
        reject(
            assembler,
            "-target",
            target,
            "-march=" + cpu,
            bad,
            "-o",
            out / "bad.o",
            message="error",
        )
    assemble("divide", "udiv r1,r2,r3\n", "cortex-a9", "-midiv")
    bad.write_text("vadd.f32 s0,s1,s2\n")
    reject(
        assembler,
        "-target",
        target,
        "-march=cortex-a9",
        "-mno-vfpv2",
        bad,
        "-o",
        out / "bad.o",
        message="error",
    )
    obj = assemble(
        "mapping",
        """
        .text
        .global entry
        .type entry,%function
    entry:
        ldr r0,=0x11223344 @ a literal in text
        b 1f
        .ltorg
    1:  bx lr
        .size entry,.-entry
    """,
    )
    assert section(obj, ".text") == struct.pack(
        "<4I", 0xE59F0000, 0xEA000000, 0x11223344, 0xE12FFF1E
    )
    assert section(obj, ".ARM.attributes").startswith(b"A")
    if shutil.which("arm-none-eabi-readelf"):
        text = run("arm-none-eabi-readelf", "-sA", obj)
        assert text.count("$a") == 2 and "$d" in text and "v4T" in text, text

    aliases = assemble(
        "aliases",
        """
        mov r0,#-1
        mov r2,#0x1234
        ldr r3,=0x1234
        cmp r4,#-2
        and r5,r1,#-16
        ldr r7,=0x12345678
        ldr r8,=0x12345678
        ldrd r0,[sp,#24]
        add r1,#4
        adds r1,#-4
        lsl r1,#4
        mul r2,r3
        push {r4}
        pop {r4}
        pop {pc}
        .pool
    """,
        "cortex-a9",
    )
    assert section(aliases, ".text") == struct.pack(
        "<17I",
        0xE3E00000,
        0xE3012234,
        0xE59F302C,
        0xE3740002,
        0xE3C1500F,
        0xE59F7024,
        0xE59F8020,
        0xE1CD01D8,
        0xE2811004,
        0xE2511004,
        0xE1A01201,
        0xE0020293,
        0xE52D4004,
        0xE49D4004,
        0xE49DF004,
        0x1234,
        0x12345678,
    )
    if shutil.which("arm-none-eabi-as"):
        ref = aliases.with_suffix(".gnu.o")
        run("arm-none-eabi-as", "-mcpu=cortex-a9", aliases.with_suffix(".s"), "-o", ref)
        assert section(aliases, ".text") == section(ref, ".text")

    system = assemble(
        "system",
        """
        mcr 15,0,r0,cr7,cr10
        mrc p15,0,apsr_nzcv,c7,c10,5
        ldrex r1,[r0,#0]
        strex r1,r2,[r0,#0]
        srs sp!,#0x13
        rfefd sp!
        srsfd sp!,#0x13
        ldr r0,[sp,#-0]
        ldc p1,c0,[r1],{7}
        bl dest(PLT)
        bne dest(PLT)
    """,
        "cortex-a9",
    )
    assert section(system, ".text") == struct.pack(
        "<11I",
        0xEE070F1A,
        0xEE17FFBA,
        0xE1901F9F,
        0xE1801F92,
        0xF8ED0513,
        0xF8BD0A00,
        0xF96D0513,
        0xE51D0000,
        0xEC910107,
        0xEBFFFFFE,
        0x1AFFFFFE,
    )
    if shutil.which("arm-none-eabi-as"):
        ref = system.with_suffix(".gnu.o")
        run("arm-none-eabi-as", "-mcpu=cortex-a9", system.with_suffix(".s"), "-o", ref)
        assert section(system, ".text") == section(ref, ".text")
    # Check that operand defaults and fields come from the loaded model.
    overlay = out / "custom.xm"
    overlay.write_text("""
        instruction "testhint" {
            architecture = "arm";
            operands = ["cc:cond", "imm:uimm8=42"];
            encoding = "cc:4 00110010000011110000 imm:8";
            builtin = false;
        }
    """)
    custom = assemble(
        "custom", "testhintne\ntesthint #7\n", "arm7tdmi", "--model=" + str(overlay)
    )
    assert section(custom, ".text") == struct.pack("<II", 0x1320F02A, 0xE320F007)


def links():
    code = """
        .global _start
    _start:
        bl fn
        b fn
        blne fn
        bx lr
        movw r2, #:lower16:fn+4
        movt r2, #:upper16:fn+4
        .word fn, fn-., fn(target1), fn(target2), fn(got), _GLOBAL_OFFSET_TABLE_-(.+8)
        .reloc ., R_ARM_PREL31, fn
        .word 0x80000000
        .reloc ., R_ARM_V4BX
        bx r2
    """
    fn = ".global fn\n.type fn,%function\nfn: bx lr\n"
    script = out / "layout.ld"
    script.write_text("""SECTIONS {
        . = 0x10000; .text : { *(.text) }
        . = 0x20000; .got : { *(.got.plt) *(.got) }
    }""")
    x = assemble("from", code, "cortex-a9")
    y = assemble("to", fn, "cortex-a9")
    opts = ["-T", script]
    image = link("cross", *opts, x, y)
    expected = struct.pack(
        "<15I",
        0xEB00000C,
        0xEA00000B,
        0x1B00000A,
        0xE12FFF1E,
        0xE300203C,
        0xE3402001,
        0x10038,
        28,
        0x10038,
        20,
        12,
        0xFFCC,
        0x80000008,
        0xE12FFF12,
        0xE12FFF1E,
    )
    assert section(image, ".text") == expected, section(image, ".text").hex()
    assert section(image, ".got") == struct.pack("<4I", 0, 0, 0, 0x10038)
    combined = link("combined.o", "-r", x, y)
    assert section(link("again", *opts, combined), ".text") == expected
    base = assemble("base", ".eabi_attribute 28, 0\nbx lr\n", "arm11mpcore")
    hard = assemble("hard", ".eabi_attribute 28, 1\nbx lr\n", "cortex-a9")
    reject(
        linker, "-r", base, hard, "-o", out / "mismatch.o", message="incompatible VFP"
    )
    # The sign of the REL addend is independent of the half being written.
    sub = assemble(
        "negative",
        """
        movw r0, #:lower16:fn-8
        movt r0, #:upper16:fn-8
        .word fn-4, fn-.-4
    """,
        "cortex-a9",
    )
    negative = link("negative.elf", "-m", "armelf", *opts, sub, y)
    assert section(negative, ".text")[:16] == struct.pack(
        "<4I", 0xE3000008, 0xE3400001, 0x1000C, 0
    )
    optional = assemble(
        "weak-tls",
        ".global _start\n_start: bx lr\n.weak optional\n.hidden optional\n"
        ".type optional,%tls_object\n.reloc .,R_ARM_TLS_IE32,optional\n.word 0\n",
    )
    assert section(link("weak-tls.elf", optional), ".got")[-4:] == bytes(4)
    if not shutil.which("arm-none-eabi-ld") or not shutil.which("arm-none-eabi-as"):
        return
    gnu = []
    for obj in (x, y):
        g = obj.with_suffix(".gnu.o")
        run("arm-none-eabi-as", "-march=armv7-a", obj.with_suffix(".s"), "-o", g)
        gnu.append(g)
    for i, objects in enumerate([(x, y), gnu, (combined,)]):
        for j, ld in enumerate([linker, "arm-none-eabi-ld"]):
            result = link(f"matrix{i}{j}", *opts, *objects, ld=ld)
            for name in (".text", ".got"):
                assert section(result, name) == section(image, name), (
                    i,
                    j,
                    name,
                    section(result, name).hex(),
                )
    assert section(
        link("gnu-negative", *opts, sub, y, ld="arm-none-eabi-ld"), ".text"
    ) == section(negative, ".text")
    for cpu in ("arm7tdmi", "cortex-a9"):
        weak = assemble(
            "weak",
            ".weak maybe\nbl maybe\nblne maybe\nb maybe\n.word maybe,maybe-.\n",
            cpu,
        )
        ours = link("weak-cross", *opts, weak)
        peer = link("weak-gnu", *opts, weak, ld="arm-none-eabi-ld")
        assert section(ours, ".text") == section(peer, ".text")
    other = assemble("local", ".word local\nlocal: .word 0\n")
    prefix = assemble("prefix", ".word 0\n")
    partial = link("local-r.o", "-r", prefix, other)
    assert section(link("local-link", *opts, partial), ".text") == struct.pack(
        "<3I", 0, 0x10008, 0
    )

    # Exercise imported Thumb relocations, including a BLX at address 2 mod 4.
    inputs = []
    for name, source in [
        (
            "client",
            """
            .thumb
            .global _start
            .thumb_func
        _start:
            movw r5, #:lower16:fun+64
            movt r5, #:upper16:fun+64
            movw r6, #:lower16:fun-128
            movt r6, #:upper16:fun-128
            movw r7, #:lower16:fun-.+64
            movt r7, #:upper16:fun-.+64
            bl fun
            nop
            bl fun
            b.w near
            nop
        """,
        ),
        (
            "callee",
            """
            .arm
            .global fun
            .type fun,%function
        fun:
            bx lr
            .thumb
            .global near
            .thumb_func
        near:
            bx lr
            nop
        """,
        ),
    ]:
        path = out / (name + ".s")
        path.write_text(".syntax unified\n.arch armv7-a\n" + source)
        inputs.append(path.with_suffix(".o"))
        run("arm-none-eabi-as", path, "-o", inputs[-1])
    ours = link("thumb-link", *opts, *inputs)
    peer = link("thumb-gnu", *opts, *inputs, ld="arm-none-eabi-ld")
    assert section(ours, ".text") == section(peer, ".text")


def external():
    gcc = shutil.which("arm-none-eabi-gcc")
    clang = shutil.which("clang-21")
    qemu = shutil.which("qemu-arm")
    gnu = shutil.which("arm-none-eabi-ld")
    if not (gcc or clang):
        sys.exit(77)
    c = out / "unit.c"
    c.write_text("""
        extern unsigned val;
        extern unsigned plus(unsigned);
        unsigned mix(unsigned x) { return plus(x*val)+3; }
    """)
    script = out / "layout.ld"
    script.write_text("""ENTRY(_start) SECTIONS {
        .text 0x10000 : { *(.text) }
        .ARM.exidx : { *(.ARM.exidx*) }
        .data 0x20000 : { *(.data) }
        .got : { *(.got.plt) *(.got) }
    }""")
    for cpu, emulator in [
        ("arm7tdmi", "ti925t"),
        ("arm946e-s", "arm946"),
        ("arm11mpcore", "arm11mpcore"),
        ("cortex-a9", "cortex-a9"),
    ]:
        caller = assemble(
            cpu + "-main",
            """
            .global _start,plus,val
            .type plus,%function
        _start:
            mov r0,#4
            bl mix
            sub r0,r0,#32
            mov r7,#1
            svc #0
        plus:
            add r0,r0,#1
            bx lr
            .data
        val: .word 7
            .section .note.GNU-stack,"",%progbits
        """,
            cpu,
        )
        isa = "-march=armv6k" if cpu == "arm11mpcore" else "-mcpu=" + cpu
        opts = ["-ffreestanding", "-O2", "-marm", isa, "-mfloat-abi=soft", c]
        objects = []
        if gcc:
            obj = out / (cpu + "-gcc.o")
            run(gcc, *opts, "-c", "-o", obj)
            listing = obj.with_suffix(".s")
            run(gcc, *opts, "-S", "-o", listing)
            ours = out / (cpu + "-from-gcc.o")
            run(assembler, "-target", target, listing, "-o", ours)
            assert section(ours, ".text") == section(obj, ".text")
            objects.extend([obj, ours])
            if cpu == "cortex-a9":
                # GCC uses a PLT suffix and a GOT offset in this static link.
                pic = out / "pic.s"
                run(gcc, *opts, "-fPIC", "-S", "-o", pic)
                ours = out / "pic.o"
                run(assembler, "-target", target, pic, "-o", ours)
                objects.append(ours)
        if clang:
            obj = out / (cpu + "-clang.o")
            run(clang, "--target=arm-none-eabi", *opts, "-c", "-o", obj)
            objects.append(obj)
        for obj in objects:
            args = ["-T", script, caller, obj]
            exe = link(obj.stem + ".elf", *args)
            if gnu:
                ref = link(obj.stem + ".gnu", *args, ld=gnu)
                if obj.name == "pic.o":
                    assert section(exe, ".got") == section(ref, ".got")
                for name in (".text", ".data"):
                    assert section(exe, name) == section(ref, name), (obj, name)
            if "clang" in obj.name:
                partial = link(obj.stem + "-combined.o", "-r", caller, obj)
                for result in (partial, exe):
                    text, _, _ = elf_section(result, ".text")
                    _, header, _ = elf_section(result, ".ARM.exidx")
                    assert (
                        header[1] == 0x70000001
                        and header[2] & 0x80
                        and header[6] == text
                    ), (result, header)
                exidx = section(exe, ".ARM.exidx")
                offset = struct.unpack_from("<i", exidx)[0]
                assert (offset + len(section(exe, ".text"))) % (1 << 31) == len(
                    section(caller, ".text")
                )
            if qemu:
                run(qemu, "-cpu", emulator, exe)

        if cpu in ("arm11mpcore", "cortex-a9"):
            fp = out / "fp.c"
            fp.write_text("double eval(double x, float y) { return x*y+x; }\n")
            caller = assemble(
                cpu + "-fp",
                """
                .eabi_attribute 28,1
                .eabi_attribute 23,3
                .global _start
            _start:
                mov r0,#7
                vmov s0,r0
                vcvt.f64.s32 d0,s0
                mov r0,#5
                vmov s2,r0
                vcvt.f32.s32 s2,s2
                bl eval
                vcvt.s32.f64 s0,d0
                vmov r0,s0
                sub r0,r0,#42
                mov r7,#1
                svc #0
                .section .note.GNU-stack,"",%progbits
            """,
                cpu,
            )
            fpu = "vfpv2" if cpu == "arm11mpcore" else "vfpv3-d16"
            for driver in ([gcc], [clang, "--target=arm-none-eabi"]):
                if not driver[0]:
                    continue
                obj = out / "fp.o"
                run(
                    *driver,
                    isa,
                    "-marm",
                    "-mfpu=" + fpu,
                    "-mfloat-abi=hard",
                    "-O2",
                    "-c",
                    fp,
                    "-o",
                    obj,
                )
                for ld in (linker, gnu):
                    if not ld:
                        continue
                    exe = link("fp.elf", caller, obj, ld=ld)
                    assert (
                        struct.unpack_from("<I", exe.read_bytes(), 36)[0] == 0x05000400
                    )
                    if qemu:
                        run(qemu, "-cpu", emulator, exe)


def runtime():
    qemu = shutil.which("qemu-arm")
    if not qemu:
        sys.exit(77)
    for cpu, emulator, extra in [
        ("arm7tdmi", "ti925t", "mov r1,#7"),
        ("arm946e-s", "arm946", "clz r1,r0\nrsb r1,r1,#34"),
        (
            "arm11mpcore",
            "arm11mpcore",
            (
                "vmov s0,r0\nvcvt.f64.s32 d1,s0\nvadd.f64 d1,d1,d1\n"
                "vcvt.s32.f64 s0,d1\nvmov r1,s0\nsub r1,r1,#35"
            ),
        ),
        ("cortex-a9", "cortex-a9", "movw r1,#7\nmovt r1,#0\ndmb ish"),
    ]:
        obj = assemble(
            cpu,
            f"""
            .global _start
        _start:
            ldr r0,=number
            ldr r0,[r0]
            bl increase
            {extra}
            cmp r1,#7
            movne r0,#1
            moveq r0,#0
            mov r7,#1
            svc #0
            .ltorg
            .data
        number: .word 20
        """,
            cpu,
        )
        callee = assemble(
            cpu + "-add", ".global increase\nincrease: add r0,r0,#1\nbx lr\n", cpu
        )
        exe = link(cpu + ".elf", obj, callee)
        run(qemu, "-cpu", emulator, exe)
    for cpu, emulator in [
        ("arm7tdmi", "ti925t"),
        ("arm946e-s", "arm946"),
        ("arm11mpcore", "arm11mpcore"),
        ("cortex-a9", "cortex-a9"),
    ]:
        thumb = out / "thumb.s"
        thumb.write_text("""
            .syntax unified
            .thumb
            .global step
            .thumb_func
        step:
            push {r4,lr}
            bl back
            pop {r4,r5}
            bx r5
        """)
        t = out / "thumb.o"
        run(assembler, "-target", target, "-march=" + cpu, thumb, "-o", t)
        obj = assemble(
            "caller",
            """
            .global _start
        _start:
            mov r0,#0
            bl step
            cmp r0,#3
            bleq step
            bl faraway
            sub r0,r0,#10
            ldr r1,=step
            tst r1,#1
            moveq r0,#1
            mov r7,#1
            svc #0
            .ltorg
            .global back
            .type back,%function
        back:
            add r0,r0,#3
            bx lr
        """,
            cpu,
        )
        ptr = assemble("pointer", ".word step,step+1,step+2,step-1,step-2\n", cpu)
        image = link(
            "pointers",
            ptr,
            t,
            obj,
            assemble("local-far", ".global faraway\nfaraway: bx lr\n", cpu),
        )
        first = struct.unpack_from("<I", section(image, ".text"))[0]
        assert first & 1
        assert section(image, ".text")[:20] == struct.pack(
            "<5I", first, first, first + 2, first - 2, first - 2
        )
        far = assemble(
            "far",
            '.section .far,"ax"\n.global faraway\nfaraway: add r0,r0,#4\nbx lr\n',
            cpu,
        )
        script = out / "far.ld"
        script.write_text(
            "ENTRY(_start) SECTIONS { .text 0x10000 : { *(.text) } .far 0x4000000 : { *(.far) } }"
        )
        exe = link("mixed.elf", "-T", script, obj, t, far)
        run(qemu, "-cpu", emulator, exe)
        if shutil.which("arm-none-eabi-as"):
            peer = out / "thumb-gnu.o"
            arch = "-march=armv6k" if cpu == "arm11mpcore" else "-mcpu=" + cpu
            run("arm-none-eabi-as", arch, thumb, "-o", peer)
            assert section(t, ".text") == section(peer, ".text")
            imported = link("imported.elf", "-T", script, obj, peer, far)
            run(qemu, "-cpu", emulator, imported)
        if shutil.which("arm-none-eabi-ld"):
            gnu = link("gnu.elf", "-T", script, obj, t, far, ld="arm-none-eabi-ld")
            run(qemu, "-cpu", emulator, gnu)
        if shutil.which("arm-none-eabi-readelf"):
            symbols = run("arm-none-eabi-readelf", "-s", exe)
            assert symbols.count("$d") >= 3 and "$t" in symbols, symbols
        if cpu == "cortex-a9":
            # BLX directly for the unconditional call, a veneer for BLEQ.
            assert section(exe, ".text")[7] in (0xFA, 0xFB)


{"external": external, "diagnostics": diagnostics, "linker": links, "runtime": runtime}[
    case
]()
