# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Thumb REL fields, state changes and execution of mixed ARM objects."""

import shutil
import struct
import subprocess
import sys
from pathlib import Path

from arm_forms import section

case, assembler, linker, directory = sys.argv[1:]
out = Path(directory).resolve()
out.mkdir(exist_ok=True, parents=True)
gnu_ld = shutil.which("arm-none-eabi-ld")
gnu_as = shutil.which("arm-none-eabi-as")
qemu = shutil.which("qemu-arm")
cpus = {
    "armv4t": "ti925t",
    "armv5t": "arm926",
    "armv5te": "arm946",
    "armv6k": "arm11mpcore",
    "armv6t2": "cortex-a9",
    "armv7-a": "cortex-a9",
}


def command(*args, reject=None):
    result = subprocess.run(args, check=False, cwd=out, capture_output=True, timeout=30)
    if reject is not None:
        assert result.returncode and reject.encode() in result.stderr, args
    elif result.returncode:
        (out / "error.log").write_bytes(result.stderr)
        raise AssertionError((args, result.returncode, out / "error.log"))
    return result.stdout.decode()


def assemble(name, text, arch="armv7-a", peer=False):
    path = out / (name + ".s")
    path.write_text(".syntax unified\n" + text + "\n")
    obj = path.with_suffix(".gnu.o" if peer else ".o")
    flags = [gnu_as] if peer else [assembler, "-target", "arm-none-eabi"]
    command(*flags, "-march=" + arch, path, "-o", obj)
    return obj


def layout(name, body):
    script = out / (name + ".ld")
    script.write_text("ENTRY(_start) SECTIONS {\n" + body + "\n}\n")
    return script


def link(name, *args, peer=False, reject=None):
    path = out / (name + (".gnu" if peer else ".cross"))
    report = command(
        gnu_ld if peer else linker, "--print-map", *args, "-o", path, reject=reject
    )
    Path(str(path) + ".map").write_text(report)
    return path


def entry(path):
    return struct.unpack_from("<I", path.read_bytes(), 24)[0]


def symbol_map(path):
    names = section(path, ".strtab")
    return {
        names[name:].split(b"\0", 1)[0].decode(): value
        for name, value, _, _, _, _ in struct.iter_unpack(
            "<IIIBBH", section(path, ".symtab")
        )
    }


def mapped(path, name):
    lines = Path(str(path) + ".map").read_text().splitlines()
    return next(int(line.split()[0], 16) for line in lines if line.endswith(" " + name))


def compare(name, script, *objects, sections=(".text",)):
    image = link(name, "-T", script, *objects)
    if gnu_ld:
        peer = link(name, "-T", script, *objects, peer=True)
        assert entry(image) == entry(peer), name
        for label in sections:
            a, b = section(image, label), section(peer, label)
            if a != b:
                at = next(
                    (i for i, (x, y) in enumerate(zip(a, b)) if x != y),
                    min(len(a), len(b)),
                )
                raise AssertionError((name, label, at, len(a), len(b)))
    return image


def fields():
    caller = """
    .global _start
    .thumb_func
_start:
    bl thumb
    blx thumb
    nop
    bl arm
    blx arm
    b.w thumb
    bne.w thumb
    b.n thumb
    bgt.n thumb
    bl plain
    b.w plain
    bne.w plain
    b.n plain
    beq.n plain
    blx untyped_arm
    nop
    .arm
    bl thumb
    blx arm
    blx thumb
    bl arm
    .thumb
    movw r12, #:lower16:thumb
    movt r12, #:upper16:thumb
    movw r3, #:lower16:thumb-16
    movt r3, #:upper16:thumb-16
    movw r3, #:lower16:thumb-.+2
    movt r3, #:upper16:thumb-.+2
    .word thumb, thumb-., thumb+2, arm
    .balign 4
    """
    callee = """
    .section .near,"ax"
    .global thumb, arm, plain, untyped_arm
    .arm
    .type arm,%function
arm:
    bx lr
untyped_arm:
    bx lr
    .thumb
plain:
    bx lr
    .thumb_func
thumb:
    bx lr
    .global odd_data
    .byte 0
odd_data:
    .byte 1,2,3
    """
    script = layout(
        "calls", ".text 0x1ff80 : { *(.text) } .near 0x20000 : { *(.near) }"
    )
    for use_gnu in [False, True] if gnu_as else [False]:
        tag = "gas" if use_gnu else "cross"
        x = assemble("calls", caller, peer=use_gnu)
        y = assemble("functions", callee, peer=use_gnu)
        image = compare(tag, script, x, y, sections=(".text", ".near"))
        assert entry(image) == 0x1FF81
        symbols = symbol_map(image)
        for name, address in [
            ("_start", 0x1FF80),
            ("thumb", 0x2000A),
            ("arm", 0x20000),
            ("odd_data", 0x2000D),
        ]:
            assert mapped(image, name) == address
            assert symbols[name] == address | int(name in ("_start", "thumb"))
        assert entry(link(tag + "-start", "-e", "thumb", "-T", script, x, y)) == 0x2000B
        assert entry(link(tag + "-arm", "-e", "arm", "-T", script, x, y)) == 0x20000
        partial = link(tag + "-partial", "-r", x, y)
        again = compare(tag + "-again", script, partial)
        assert section(again, ".text") == section(image, ".text")
        data = section(image, ".text")
        for at, exchange in [(0, False), (4, False), (10, True), (14, True)]:
            assert bool(data[at + 3] & 16) != exchange
        assert data[55] in (0xFA, 0xFB) and data[59] == 0xEB

    # Odd addends are combined with the physical address before setting T.
    offsets = assemble(
        "offsets",
        """
    .thumb_func
    .global _start
_start:
    .word thumb, thumb+1, thumb-1, thumb-2
    movw r0, #:lower16:thumb+1
    movw r1, #:lower16:thumb-1
    """,
    )
    result = link("offsets", "-T", script, offsets, y)
    data = section(result, ".text")
    assert struct.unpack_from("<4I", data) == (0x2000B, 0x2000B, 0x20009, 0x20009)
    assert (data[18], data[22]) == (11, 9)

    # PC12 rounds P down even for a second-halfword site. Exercise both
    # signs of the REL field and both directions. GNU ld versions that
    # check the signed result as unsigned reject backward literals.
    literal = assemble(
        "pc",
        """
    .global _start
    .thumb_func
_start:
    nop
    ldr.w r4, target+12
    ldrb.w r2, target-2
    ldrsh.w r7, target
    nop
    """,
    )
    target = assemble(
        "target", '.section .literal,"a"\n.global target\ntarget: .word 1'
    )
    for delta in (-4083, -256, 32, 4087):
        script = layout(
            "pc",
            f".text 0x20000 : {{ *(.text) }} .literal {0x20000 + delta} : {{ *(.literal) }}",
        )
        name = "pc" + str(delta)
        image = (
            compare(name, script, literal, target)
            if delta > 0
            else link(name, "-T", script, literal, target)
        )
        data = section(image, ".text")
        for at, expected in [(2, delta + 8), (6, delta - 10), (10, delta - 12)]:
            head, tail = struct.unpack_from("<HH", data, at)
            assert (tail & 4095) * (1 if head & 128 else -1) == expected
    link(
        "pc-overflow",
        "-T",
        layout(
            "bad", ".text 0x20000 : { *(.text) } .literal 0x21000 : { *(.literal) }"
        ),
        literal,
        target,
        reject="Thumb literal out of range",
    )


def branches():
    weak = assemble(
        "weak",
        """
    .global _start
    .thumb_func
_start:
    .weak missing
    bl missing
    b.w missing
    bne.w missing
    b.n missing
    beq.n missing
    """,
    )
    image = compare("weak", layout("weak", ".text 0x40 : { *(.text) }"), weak)
    data = section(image, ".text")
    assert struct.unpack_from("<II", data) == (0x8000F3AF, 0x8000F3AF)
    assert struct.unpack_from("<HH", data, 12) == (0xE7D8, 0xD0D7)

    target = assemble(
        "branch-target",
        """
    .section .to,"ax"
    .global to
    .thumb_func
to:
    bx lr
    """,
    )
    arm = assemble(
        "arm-target", '.section .to,"ax"\n.global to\n.type to,%function\nto: bx lr'
    )
    for op, limit, size in [
        ("bne.n", 256, 2),
        ("b.n", 2048, 2),
        ("bgt.w", 1 << 20, 4),
        ("b.w", 1 << 24, 4),
    ]:
        site = assemble(op, ".global _start\n.thumb_func\n_start: " + op + " to")
        for delta in [-limit, limit - 8, limit - 2, -limit - 2, limit]:
            start = 0x2000000
            script = layout(
                "range",
                f".text {start} : {{ *(.text) }} .to {start + 4 + delta} : {{ *(.to) }}",
            )
            name = op + str(delta)
            if -limit <= delta < limit:
                if op == "b.w" and delta == limit - 2:
                    # GNU ld can insert a veneer for the last in-range halfword.
                    result = link(name, "-T", script, site, target)
                    assert struct.unpack("<HH", section(result, ".text")) == (
                        0xF3FF,
                        0x97FF,
                    )
                else:
                    result = compare(name, script, site, target)
                assert len(section(site, ".text")) == size
                assert len(section(result, ".text")) <= 4
            elif size == 2:
                link(name, "-T", script, site, target, reject="narrow Thumb branch")
            else:
                data = section(link(name, "-T", script, site, target), ".text")
                assert (
                    len(data) == 16
                    and struct.unpack_from("<I", data, 12)[0] == (start + 4 + delta) | 1
                )
        if size == 2:
            script = layout(
                "opposite", ".text 0x10000 : { *(.text) } .to 0x10020 : { *(.to) }"
            )
            link(op + "-arm", "-T", script, site, arm, reject="narrow Thumb branch")

    # Cover S, J1 and J2 independently, including nonzero REL addends.
    source = ".global _start\n.thumb_func\n_start:\n"
    for d in (-900000, -300000, -2, 0, 262146, 524290, 900000):
        source += f"    bne.w to{d:+}\n"
    site = assemble("split", source)
    script = layout("split", ".text 0x200000 : { *(.text) } .to 0x200800 : { *(.to) }")
    compare("split", script, site, target)

    # BLX aligns PC before testing its reach at P == 2 mod 4.
    for arch in cpus:
        wide = arch in ("armv6t2", "armv7-a")
        limit = 1 << (24 if wide else 22)
        call = assemble(
            "call-" + arch, ".global _start\n.thumb_func\n_start: nop\nbl to\nnop", arch
        )
        for state in ["thumb", "arm"]:
            callee = assemble(
                "call-to",
                '.section .to,"ax"\n.global to\n'
                + (".thumb_func" if state == "thumb" else ".type to,%function")
                + "\nto: bx lr",
                arch,
            )
            for extra in (0, 4):
                dest = 0x2000000 + 4 - limit - extra
                script = layout(
                    "blx", f".text 0x2000000 : {{ *(.text) }} .to {dest} : {{ *(.to) }}"
                )
                data = section(link("blx-" + arch, "-T", script, call, callee), ".text")
                direct = not extra and arch != "armv4t" and state == "arm"
                assert (len(data) == 8) == direct, (arch, state, extra)
                if direct:
                    assert not data[5] & 16
                else:
                    assert struct.unpack_from("<I", data, len(data) - 4)[
                        0
                    ] == dest | int(state == "thumb")


def partial():
    if not gnu_as:
        return
    # A leading input moves .to within the combined section. Each REL
    # field referring to its section symbol must pick up the displacement.
    site = assemble(
        "section",
        """
        .global _start
        .thumb_func
    _start:
        .reloc ., R_ARM_THM_JUMP8, .to
        .inst.n 0xd0fe
        .reloc ., R_ARM_THM_JUMP11, .to
        .inst.n 0xe7fe
        .reloc ., R_ARM_THM_JUMP19, .to
        .inst.w 0xf47faffe
        .reloc ., R_ARM_THM_JUMP24, .to
        .inst.w 0xf7ffbffe
        .reloc ., R_ARM_THM_CALL, .to
        .inst.w 0xf7fffffe
        .reloc ., R_ARM_THM_PC12, .to
        .inst.w 0xf85f1004
        .section .to,"ax"
        bx lr
    """,
        peer=True,
    )
    prefix = assemble("prefix", '.section .to,"ax"\n.thumb\n.space 12')
    script = layout("section", ".text 0x10000 : { *(.text) } .to 0x10040 : { *(.to) }")
    combined = link("merged", "-r", prefix, site)
    direct = compare("direct", script, prefix, site)
    again = compare("indirect", script, combined)
    assert section(again, ".text") == section(direct, ".text")
    overflow = assemble("overflow", '.section .to,"ax"\n.thumb\n.space 260')
    link("too-big", "-r", overflow, site, reject="addend does not fit")


def execute(path, cpu):
    command(qemu, "-cpu", cpu, path)


def run_veneers():
    if not qemu:
        sys.exit(77)
    # A long Thumb-1 function can be out of reach of its caller even
    # when both symbols were assembled into the same section.
    local = assemble(
        "local",
        """
        .thumb_func
    callee:
        movs r0,#0
        bx lr
        .space 4194304
        .global _start
        .thumb_func
    _start:
        bl callee
        movs r7,#1
        svc #0
        """,
        "armv4t",
    )
    execute(link("local", local), "ti925t")
    # A positive addend produces a negative offset from Align(PC, 4).
    value = assemble(
        "back", '.section .literal,"a"\n.global back\nback: .word 1,2,3,42'
    )
    read = assemble(
        "read",
        """
        .global _start
        .thumb_func
    _start:
        nop
        ldr.w r0,back+12
        subs r0,#42
        movs r7,#1
        svc #0
    """,
    )
    script = layout("read", ".text 0x10000 : { *(.literal) *(.text) }")
    execute(link("read", "-T", script, read, value), "cortex-a9")
    # The first conditional branch falls through the thunk section to
    # the next input. The second actually takes the distant branch.
    for arch, cpu in cpus.items():
        wide = arch in ("armv6t2", "armv7-a")
        call = "bne.w far" if wide else "bl far"
        start = assemble(
            "guard-" + arch,
            """
            .section .one,"ax"
            .global _start
            .thumb_func
        _start:
            movs r0,#0
            cmp r0,#1
        """
            + ("nop\nbeq.w far" if wide else "bl add_one"),
            arch,
        )
        second = assemble(
            "after-" + arch,
            """
            .section .two,"ax"
            .thumb
        """
            + call
            + """
            movs r0,#1
            movs r7,#1
            svc #0
        """,
            arch,
        )
        far = assemble(
            "far-" + arch,
            """
            .section .far,"ax"
            .global far,add_one
            .type add_one,%function
        add_one:
            add r0,r0,#1
            bx lr
            .type far,%function
        far:
        """
            + ("" if wide else "sub r0,r0,#1\n")
            + """
            mov r7,#1
            svc #0
        """,
            arch,
        )
        script = layout(
            "guard",
            """
            .one 0x10000 : { *(.one) }
            .two : { *(.two) }
            .far 0x4000000 : { *(.far) }
        """,
        )
        image = link("guard-" + arch, "-T", script, start, second, far)
        execute(image, cpu)
        assert {"$a", "$t", "$d"} <= symbol_map(image).keys()

    # These veneers occupy more than a single narrow B can skip.
    count = 135
    prefix = (
        '.section .one,"ax"\n.global _start\n.thumb_func\n_start: movs r0,#0\nnop\n'
    )
    caller = assemble(
        "many", prefix + "".join(f"bl far{i}\n" for i in range(count)), "armv4t"
    )
    end = assemble(
        "many-end",
        f'.section .two,"ax"\n.thumb\nsubs r0,#{count}\nmovs r7,#1\nsvc #0',
        "armv4t",
    )
    funcs = assemble(
        "many-targets",
        '.section .far,"ax"\n'
        + "".join(
            f".global far{i}\n.type far{i},%function\nfar{i}: add r0,r0,#1\nbx lr\n"
            for i in range(count)
        ),
        "armv4t",
    )
    execute(link("many", "-T", script, caller, end, funcs), cpus["armv4t"])


def compile_peer(compiler, arch, state):
    thumb = state == "thumb"
    first, second = ("a_leaf", "t_leaf") if thumb else ("t_leaf", "a_leaf")
    path = out / f"{state}.c"
    path.write_text(f"""
        typedef int (*fn)(int);
        extern int a_leaf(int), t_leaf(int);
        fn volatile table_{state}[] = {{ {first}, {second} }};
        __attribute__((section(".{state}code")))
        int c_{state}(int x) {{
            fn a = table_{state}[0], b = table_{state}[1];
            if (a != {first} || b != {second} || ((unsigned)a & 1) != {int(not thumb)}
                || ((unsigned)b & 1) != {int(thumb)}) return 100;
            x = {first}(x);
            x = a(x);
            return b(x);
        }}
    """)
    obj = out / (arch + "-" + Path(compiler[0]).name + "-" + state + ".o")
    command(
        *compiler,
        "-march=" + arch,
        "-m" + state,
        "-mfloat-abi=soft",
        "-O2",
        "-ffreestanding",
        "-fno-unwind-tables",
        "-fno-asynchronous-unwind-tables",
        "-c",
        path,
        "-o",
        obj,
    )
    return obj


def run_interworking():
    gcc, clang = shutil.which("arm-none-eabi-gcc"), shutil.which("clang-21")
    if not qemu or not (gcc or clang):
        sys.exit(77)
    drivers = []
    if gcc:
        drivers.append([gcc])
    if clang:
        drivers.append([clang, "--target=arm-none-eabi"])
    total = 0
    for arch, cpu in cpus.items():
        wide = arch in ("armv6t2", "armv7-a")
        asm = (
            """
            .section .head,"ax"
            .global _start
            .thumb_func
        _start:
            movs r0,#0
            bl c_arm
            bl arm_tail
            bl thumb_tail
            bl c_thumb
            ldr r3,=c_arm
            bl indirect
            ldr r3,=c_thumb
        """
            + (
                """
            movw r1, #:lower16:c_thumb
            movt r1, #:upper16:c_thumb
            cmp r1,r3
            bne bad
        """
                if wide
                else ""
            )
            + """
            bl indirect
            cmp r0,#27
            bne bad
            movs r0,#0
            b done
        bad:
            movs r0,#1
        done:
            movs r7,#1
            svc #0
        indirect:
            bx r3
            .ltorg
            .section .armcode,"ax"
            .arm
            .global arm_tail,a_leaf
            .type arm_tail,%function
        arm_tail:
            b c_thumb
            .type a_leaf,%function
        a_leaf:
            add r0,r0,#2
            bx lr
            .section .thumbcode,"ax"
            .global t_leaf,thumb_tail
            .thumb_func
        t_leaf:
            adds r0,r0,#1
            bx lr
            .thumb_func
        thumb_tail:
        """
            + ("b.w c_arm" if wide else "ldr r3,=c_arm\nbx r3\n.ltorg")
        )
        main = assemble("bridge-" + arch, asm, arch)
        for compiler in drivers:
            arm = compile_peer(compiler, arch, "arm")
            thumb = compile_peer(compiler, arch, "thumb")
            for addr in (0x14000, 0x4000000):
                script = layout(
                    "mixed",
                    f"""
                    .low 0x10000 : {{ *(.head) *(.armcode) }}
                    .high {addr} : {{ *(.thumbcode) *(.text .text.*) }}
                    .data : {{ *(.data .data.*) *(.rodata .rodata.*) }}
                    .ARM.exidx : {{ *(.ARM.exidx*) }}
                """,
                )
                name = f"{arch}-{Path(compiler[0]).name}-{addr}"
                for peer in [False, True] if gnu_ld else [False]:
                    path = link(
                        name, "--gc-sections", "-T", script, main, arm, thumb, peer=peer
                    )
                    assert entry(path) == 0x10001
                    execute(path, cpu)
                    total += 1
                print(name, "passed", flush=True)
    print(total, "mixed executables passed")


if case == "fields":
    fields()
    branches()
    partial()
elif case == "veneers":
    run_veneers()
else:
    assert case == "interworking"
    run_interworking()
