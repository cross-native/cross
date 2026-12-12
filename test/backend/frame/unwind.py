# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Model records, DWARF frame oracle and a standalone stack walk."""
import platform
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

check, arch, cc, assembler, linker, directory = sys.argv[1:]
here = Path(__file__).resolve().parent
root = Path(directory)
root.mkdir(exist_ok=True, parents=True)
triple, flags, sp, fp, saved, emulator = {
    "x86_64": ("x86_64-unknown-linux-gnu", ["-mabi=sysv_abi"], "rsp", "rbp", ["r12", "rbx"], ""),
    "aarch64": ("aarch64-none-elf", [], "sp", "x29", ["x20", "x19", "x30"], "qemu-aarch64"),
    "mips-o32": ("mips-unknown-elf", ["-march=vr4300", "-mabi=o32"], "sp", "fp", ["s1", "s0", "ra"], "qemu-mips"),
    "mips-n64": ("mips64-unknown-elf", ["-march=mips64", "-mabi=n64"], "sp", "fp", ["s1", "s0", "ra"], "qemu-mips64"),
}[arch]
target = ["-target", triple, *flags]
compile_flags = [*target, "-O2", "-fomit-frame-pointer", "-fno-optimize-sibling-calls"]
width = 4 if arch == "mips-o32" else 8


def run(*args, error=None):
    result = subprocess.run(args, cwd=root, capture_output=True, text=True, timeout=60)
    if error:
        assert result.returncode and error in result.stderr, (args, result.stderr)
        return result.stderr
    assert not result.returncode, (args, result.returncode, result.stdout, result.stderr)
    return result.stdout


def model(text, name="model.xm"):
    (root / name).write_text(text)
    return "--model=" + name


def walk():
    if platform.system() != "Linux" or (emulator and not shutil.which(emulator)):
        sys.exit(77)
    if not emulator and platform.machine() != "x86_64":
        sys.exit(77)
    startup = {
        "x86_64": "call outer\n movl %eax, %edi\n movl $60, %eax\n syscall",
        "aarch64": "bl outer\n mov x8, #93\n svc #0",
        "mips-o32": ".set noreorder\n addiu $sp, $sp, -32\n jal outer\n nop\n move $4, $2\n li $2, 4001\n syscall",
        "mips-n64": ".set noreorder\n jal outer\n nop\n move $4, $2\n li $2, 5058\n syscall",
    }[arch]
    (root / "start.s").write_text(".text\n.globl _start\n_start:\n " + startup + "\n")
    run(assembler, *target, "start.s", "-o", "start.o")
    (root / "layout.ld").write_text("""
ENTRY(_start)
SECTIONS {
 . = 0x400000;
 .text : { *(.text .text.*) }
 frames : { frames_begin = .; *(frames) frames_end = .; }
 . = ALIGN(65536);
 .data : { *(.data .data.*) }
 .bss : { *(.bss .bss.*) }
}
""")
    preserved = {
        "x86_64": "r13, r12, rbx, rbp, r15, r14",
        "aarch64": "x19, x30, x20, x21, x22, x23, x24, x25, x26, x27, x28",
    }.get(arch, "s1, ra, s0, s2, s3, s4, s5, s6, s7, fp")
    layout = model(f"""
unwind "chain" {{
    format = records;
    section = frames;
    registers = [{preserved}];
    save_order = descending;
    save_stride = {width};
    field "start" {{ value = start; width = {width}; }}
    field "end" {{ value = end; width = {width}; }}
    field "size" {{ value = cfa_offset; width = {width}; }}
    field "ret" {{ value = ra_offset; width = {width}; signed = true; absent = 0; }}
}}
""")
    run(cc, *compile_flags, "-ffunction-sections", "-fshrink-wrap", "-fshrink-wrap-separate",
        layout, "-funwind-format=chain", "-funwind-tables", "-c", here / "unwind_walk.x", "-o", "chain.o")
    run(linker, "--gc-sections", "-T", "layout.ld", "start.o", "chain.o", "-o", "chain")
    if shutil.which("llvm-readelf"):
        names = run("llvm-readelf", "-Ws", "chain")
        assert "unused_frame" not in names, names
        bounds = [int(re.search(rf"\d+: ([a-f0-9]+).* {name}$", names, re.M)[1], 16)
                  for name in ("frames_begin", "frames_end")]
        assert bounds[1] - bounds[0] == 4 * 4 * width, names
    run(*([emulator] if emulator else []), str(root.resolve() / "chain"))


if check == "walk":
    walk()
    sys.exit(0)

(root / "probe.x").write_text("""
global void callee();
global uptr probe(in uptr x, in uptr y) {
    callee();
    return x + y;
}
""")
probe = [cc, *compile_flags, "-fno-omit-frame-pointer", "probe.x"]
select = "-funwind-format=trace"
tables = "-funwind-tables"
asynchronous = "-fasynchronous-unwind-tables"
format_text = 'format = records; section = frames;'
field = 'field "bytes" { value = length; width = 4; }'
registers = [*saved, fp]
names = ", ".join(registers)
base = f"""
unwind "base" {{
    {format_text}
    cfa_registers = [{fp}, {sp}];
    frame_registers = [{sp}, {fp}];
    registers = [{names}];
    {field}
}}
unwind "trace" {{
    inherits = "base";
    granularity = range;
    field "cfa" {{ value = cfa_register; width = 1; }}
    field "size" {{ value = cfa_offset; width = 1; scale = {width}; }}
    field "frame" {{ value = frame_register; width = 1; absent = 255; }}
    field "distance" {{ value = frame_offset; width = 1; absent = 255; }}
    field "ra" {{ value = ra_offset; width = 2; signed = true; absent = -1; }}
    field "mask" {{ value = saved_mask; width = 1; }}
    field "base" {{ value = save_base; width = 1; signed = true; absent = 0; }}
    field "home" {{ value = "save:{saved[0]}"; width = 1; signed = true; absent = 0; }}
}}
profile "custom" {{ target = "{triple}"; unwind = "trace"; }}
"""
layout = model(base)
printing = [cc, *target, layout, "--print-model-entry=unwind:trace"]
flat = run(*printing)
assert flat.index('field "bytes"') < flat.index('field "home"') and "inherits" not in flat, flat
assert run(*printing, model(flat, "flat.xm")) == flat
override = model("""unwind "trace" {
    replaces = true; inherits = "trace";
    field "bytes" { value = length; width = 2; }
    remove field "distance";
}""", "override.xm")
changed = run(*printing, override)
assert changed.index('field "bytes"') < changed.index('width = 2;') < changed.index('field "cfa"')
assert 'field "distance"' not in changed
assert 'format = "cfi"' in run(cc, *target, "--print-model-entry=unwind:cfi")
default = run(*probe, "-S", "-o", "-")
assert default == run(*probe, "-S", layout, select, "-o", "-")
builtin = run(*probe, "-S", tables, "-o", "-")
assert ".cfi_startproc" in builtin
assert builtin == run(*probe, "-S", layout, "-mprofile=custom", tables, "-funwind-format=cfi", "-o", "-")
assembly = run(*probe, "-S", layout, select, asynchronous, "-o", "-")
assert assembly == run(*probe, "-S", layout, "-mprofile=custom", asynchronous, "-o", "-")
assert '"ao",@progbits,' in assembly and ".cfi_" not in assembly, assembly
jump = 'register void *link "ra"; $::_jr(link);' if arch.startswith("mips") else "$::_ret();"
(root / "naked.x").write_text("[[naked]] global void leaf() { " + jump + " }\n")
naked = run(cc, *compile_flags, layout, select, asynchronous, "-S", "naked.x", "-o", "-")
assert "leaf:" in naked and "cross.unwind" not in naked and ".cfi_" not in naked, naked
(root / "rows.s").write_text(assembly)
run(assembler, *target, "rows.s", "-o", "rows.o")
run(*probe, "-c", layout, select, asynchronous, "-g", "-o", "both.o")
run(*probe, "-c", asynchronous, "-g", "-o", "builtin.o")

for declaration, message in [
    ("", "'format'"),
    ("format = records;", "'section'"),
    (format_text + 'field "a" { value = end; }', "'width'"),
    (format_text + field.replace("length", "mystery"), "unknown unwind fact"),
    (format_text + field.replace("length", '"save:noreg"'), "unknown register"),
    (format_text + field.replace("4", "3"), "width must be"),
    (format_text + field.replace("4", "0"), "width must be"),
    (format_text + field + 'save_order = ascending;', "save_stride"),
    (format_text + field.replace("width", "scale = 0; width"), "scale must be positive"),
    (format_text + field.replace("width = 4", "width = 1; absent = 256"), "does not fit"),
    (format_text + field.replace("width = 4", "width = 1; signed = true; absent = -129"), "does not fit"),
    (format_text + field + f"registers = [{sp}, {sp}];", "duplicate unwind register"),
]:
    bad = model('unwind "bad" {' + declaration + '}', "bad.xm")
    run(cc, *target, bad, "--print-model-entry=unwind:bad", error=message)
run(*probe, "-S", "-funwind-format=seh", "-o", "-", error="requires COFF")
run(*probe, "-S", "-funwind-format=missing", "-o", "-", error="unknown unwind entry")
for text, message in [
    (base.replace("granularity = range;", ""), "function granularity"),
    (base.replace(f"[{fp}, {sp}]", f"[{sp}]"), "cfa_registers"),
    (base.replace(f"[{sp}, {fp}]", "[]"), "frame_registers"),
    (base.replace(f"[{names}]", "[]"), "all_saves"),
    (base.replace(f"scale = {width}", "scale = 3"), "multiple of scale"),
    (base.replace("absent = 255;", ""), "requires an absent"),
]:
    diag = run(*probe, "-S", model(text, "bad.xm"), select, asynchronous, "-o", "-", error=message)
    assert "probe.x:" in diag, diag

# Reversing the first two saves changes the allocation of their homes.
# Include the link register in the same ordered group on both RISC targets.
ordered = f"""unwind "trace" {{
    {format_text} registers = [{names}]; save_order = ascending; save_stride = {width};
    field "first" {{ value = "save:{saved[0]}"; width = 2; signed = true; }}
    field "second" {{ value = "save:{saved[1]}"; width = 2; signed = true; }}
}}"""
ordered_flags = [*compile_flags, tables, select, "-fshrink-wrap", "-fshrink-wrap-separate"]
asm = run(cc, *ordered_flags, model(ordered, "ordered.xm"), "-S", "probe.x", "-o", "-")
first, second = map(int, re.findall(r"\.short (-?\d+)", asm))
assert second - first == width, asm
desc = run(cc, *ordered_flags, model(ordered.replace("ascending", "descending"), "desc.xm"),
           "-S", "probe.x", "-o", "-")
first, second = map(int, re.findall(r"\.short (-?\d+)", desc))
assert first - second == width, desc

# A partial mask must still describe consecutive saves. Exercise more
# than two pair transfers and a link register between two GPRs.
(root / "many.x").write_text("""
global void callee();
global uptr many(in uptr a, in uptr b, in uptr c, in uptr d, in uptr e, in uptr f) {
    callee();
    return a + b + c + d + e + f;
}
""")
group = {
    "x86_64": "r15, r13, rbx, r14, r12, rbp",
    "aarch64": "x21, x20, x30, x23, x22, x19, x24",
}.get(arch, "s2, s1, ra, s3, s4, s0, s5")
partial = model(f"""unwind "trace" {{
    {format_text} granularity = range; registers = [{group}]; all_saves = false;
    save_order = descending; save_stride = {width};
    field "mask" {{ value = saved_mask; width = 1; }}
    field "base" {{ value = save_base; width = 2; signed = true; absent = 0; }}
}}""", "partial.xm")
ranges = run(cc, *compile_flags, asynchronous, select, partial, "-S", "many.x", "-o", "-")
masks = [int(n) for n in re.findall(r"\.byte (\d+)", ranges)]
assert max(mask.bit_count() for mask in masks) >= 5, ranges
run(cc, *ordered_flags, model(ordered.replace(f"stride = {width}", "stride = 1"), "bad.xm"),
    "-S", "probe.x", "-o", "-", error="save_stride")

if not shutil.which("readelf") or not shutil.which("llvm-objcopy"):
    sys.exit(77)


def dump(obj, section):
    run("llvm-objcopy", f"--dump-section={section}=dump.bin", obj, "copy.o")
    return (root / "dump.bin").read_bytes()


# Decode each actual row with no padding. Compare every interval, including
# simultaneous state changes, with the independent DWARF decoder.
assert dump("builtin.o", ".debug_frame") == dump("both.o", ".debug_frame")
data = dump("both.o", "frames")
assert data == dump("rows.o", "frames")
assert ".eh_frame" not in run("readelf", "-WS", "both.o")
frames = run("readelf", "-wF", "both.o").split(" FDE ")[1]
end = int(re.search(r"pc=\w+\.\.(\w+)", frames)[1], 16)
columns = frames.splitlines()[1].split()[2:]
mips = {"sp": "r29", "fp": "r30", "s0": "r16", "s1": "r17"}
aliases = mips if arch.startswith("mips") else {"x30": "ra"}
rows = []
frame = None
for line in frames.splitlines()[2:]:
    if not line.strip():
        break
    pc, rule, *cells = line.split()
    cfa, displacement = rule.split("+")
    homes = {reg: int(cell[1:]) for reg, cell in zip(columns, cells) if cell.startswith("c")}
    offsets = [homes.get(aliases.get(reg, reg)) for reg in registers]
    mask = sum(1 << i for i, offset in enumerate(offsets) if offset is not None)
    first = next((offset for offset in offsets if offset is not None), 0)
    on_sp = cfa == aliases.get(sp, sp)
    if not on_sp:
        frame = int(displacement)
    if offsets[-1] is None:
        frame = None
    rows.append((int(pc, 16), int(on_sp), int(displacement) // width,
                 255 if frame is None else 1, 255 if frame is None else frame,
                 homes.get("ra", -1), mask, first, offsets[0] or 0))
expected = [(limit - row[0], *row[1:]) for row, limit in zip(rows, [r[0] for r in rows[1:]] + [end])]
encoding = (">" if arch.startswith("mips") else "<") + "IBBBBhBbb"
actual = list(struct.iter_unpack(encoding, data))
assert len(expected) >= 5 and actual == expected, (actual, expected, frames, assembly)

if arch != "x86_64":
    words = model(base.replace("value = length;", "value = length; scale = 4;"), "words.xm")
    run(*probe, "-c", words, select, asynchronous, "-o", "words.o")
    scaled = list(struct.iter_unpack(encoding, dump("words.o", "frames")))
    assert scaled == [(size // 4, *facts) for size, *facts in actual], scaled

# Split parts each own a separate linked table, even without address fields.
hot = here.parents[1] / "target" / "mips" / "hot_cold.x"
parts = model(f'unwind "trace" {{ {format_text} all_saves = false; {field} }}', "parts.xm")
split = run(cc, *compile_flags, "-fno-eval-calls", f"-fprofile-sample-use={hot.with_suffix('.prof')}",
            "-ffunction-sections", "-freorder-blocks-and-partition", tables, select, parts, "-S", hot, "-o", "-")
assert ".cold:" in split and re.search(r'@progbits,\.Lcross\.unwind\.\w+\.cold\.0', split), split

# Relocations are relative to each field. With no root referring to the
# table, both the Cross and GNU linkers must retain just the live row.
(root / "gc.x").write_text("global u32 live() { return 1; }\nglobal u32 dead() { return 2; }\n")
location = model(f"""unwind "trace" {{
    {format_text} all_saves = false;
    field "pc" {{ value = start; width = 4; signed = true; address = pc_relative; }}
    field "end" {{ value = end; width = 4; signed = true; address = pc_relative; }}
}}""", "locations.xm")
run(cc, *compile_flags, "-ffunction-sections", location, select, tables, "-c", "gc.x", "-o", "gc.o")
sections = run("readelf", "-WS", "gc.o")
for name in ("live", "dead"):
    number = re.search(rf"\[\s*(\d+)\] \.text\.{name}\s", sections)[1]
    assert re.search(rf"\] frames\s+PROGBITS.* AL\s+{number}\s+0\s+4", sections), sections
gnu = {"x86_64": "ld.bfd", "aarch64": "aarch64-linux-gnu-ld", "mips-o32": "mips64-elf-ld"}.get(arch)
for ld in (linker, gnu):
    if not ld or not shutil.which(ld):
        continue
    run(ld, "--gc-sections", "-e", "live", "-o", "gc", "gc.o")
    sections = run("readelf", "-WS", "gc")
    start = int(re.search(r"\] frames\s+PROGBITS\s+(\w+)", sections)[1], 16)
    symbols = run("readelf", "-Ws", "gc")
    assert " dead\n" not in symbols, symbols
    address, size = re.search(r"\d+: (\w+)\s+(\d+)\s+FUNC.* live$", symbols, re.M).groups()
    begin, end = struct.unpack((">" if arch.startswith("mips") else "<") + "ii", dump("gc", "frames"))
    assert start + begin == int(address, 16) and end + 4 - begin == int(size), (sections, symbols, begin, end)

if arch == "x86_64":
    # A discarded COMDAT's link-order data follows it even without GC.
    (root / "group.s").write_text("""
.section .text.copy,"axG",@progbits,copy,comdat
.globl copy
copy:
    ret
.section frames,"ao",@progbits,copy
    .quad copy
""")
    run(assembler, *target, "group.s", "-o", "group.o")
    run(linker, "-e", "copy", "group.o", "group.o", "-o", "groups")
    assert len(dump("groups", "frames")) == 8

    for triple, section, attr in [("x86_64-w64-windows-gnu", ".frames", "associative"),
                                  ("x86_64-apple-darwin", "__TEXT,__frames", "live_support")]:
        args = [cc, "-target", triple, "-O2", tables]
        custom = model(f"""unwind "trace" {{ format = records; section = "{section}";
            all_saves = false; field "pc" {{ value = start; width = 8; }} }}""", "object.xm")
        assembly = run(*args, custom, select, "-S", "gc.x", "-o", "-")
        assert attr in assembly and ".seh_" not in assembly and ".cfi_" not in assembly, assembly
        run(*args, custom, select, "-c", "gc.x", "-o", "custom.o")
        if shutil.which("llvm-readobj"):
            details = run("llvm-readobj", "--sections", "--symbols", "custom.o")
            assert ("Selection: Associative" if attr == "associative" else "LiveSupport") in details, details
        if attr == "associative":
            assert ".seh_proc" in run(*args, "-S", "gc.x", "-o", "-")
            run(*args, "-funwind-format=cfi", "-S", "gc.x", "-o", "-", error="requires ELF")

    (root / "wide.x").write_text("""
global void escape(volatile u8 *p);
global void wide() { stack volatile u8 bytes[256]; escape(bytes); }
""")
    short = model(f"""unwind "trace" {{ {format_text} all_saves = false;
        field "cfa" {{ value = cfa_offset; width = 1; }} }}""", "short.xm")
    run(cc, *compile_flags, short, select, tables, "-S", "wide.x", "-o", "-", error="does not fit")
    bad_length = model(base.replace("value = length;", "value = length; scale = 3;"), "length.xm")
    run(*probe, bad_length, select, asynchronous, "-S", "-o", "-", error="multiple of scale")
    realigned = model(f"""unwind "trace" {{ {format_text} all_saves = false;
        frame_registers = [rbp]; cfa_registers = [rbp, rsp]; {field} }}""", "realigned.xm")
    run(cc, *compile_flags, realigned, select, tables, "-DREALIGNED", "-S",
        here.parents[1] / "middle" / "frame_addresses.x", "-o", "-", error="anchored CFA")
