# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise cache replay, move selection, recorded places and final image constraints."""
import gzip
import shlex
import struct
import subprocess
import sys
from pathlib import Path

target, assembler, linker, output = sys.argv[1:]
root = Path(output).resolve()
root.mkdir(parents=True, exist_ok=True)
mips = target == "mips"


def run(*args, error=None):
    result = subprocess.run(args, cwd=root, text=True, capture_output=True)
    if error:
        assert result.returncode and error in result.stderr, result
    else:
        assert not result.returncode, result
    return result.stderr


def write(name, contents):
    (root / name).write_text(contents)


def section(name, instruction, symbol=None):
    symbol = symbol or name
    return f'''.section .text.{name},"ax",@progbits
.globl {symbol}
.type {symbol},@function
{symbol}:
{instruction}
.space 28
.size {symbol},.-{symbol}
'''


def positions(name):
    with (root / name).open() as stream:
        assert next(stream).strip() == "cache-map 1"
        rows = [shlex.split(line) for line in stream if line[0] not in "@="]
    return {fields[-1]: int(fields[0], 16) for fields in rows}


def steps(name, addresses, runs=False):
    words = []
    for address in addresses:
        if runs:
            words.extend((address | 0x80000000, 0x30001))
        else:
            index = (address % 32) // 4
            words.append((index << 27) | (index << 24) | (address // 32))
    (root / name).write_bytes(struct.pack(f"<{len(words)}I", *words))
    return f"--cache-trace={'run' if runs else 'line'}:{name}"


write("cpus.xm", "\n".join(
    f'''cpu "{name}" {{
    architecture = "{target}";
    cache "l1i" {{ level = 1; kind = "instruction"; size = {size}; line = 32; ways = {ways}; replacement = "lru"; }}
    cache "l1d" {{ level = 1; kind = "data"; size = {size}; line = 16; ways = {ways}; replacement = "fifo"; }}
}}''' for name, size, ways in (("small-direct", 128, 1), ("small-assoc", 256, 2))
))
nop = "nop"
hot = 0x1080
far = 0x21000 if mips else 0x100ffc
far_anchor = 0x1080 if mips else 0x107c
branch = "beq $4,$5,hot" if mips else "b.eq hot"
asm = ".set noreorder\n" if mips else ""
asm += section("anchor", nop) + section("rival", nop) + section("flex.hot", nop, "hot")
asm += section("flex.spare", nop) + section("branch", branch)
write("input.s", asm)
flags = ["-march=vr4300", "-mabi=32"] if mips else []
run(assembler, "-target", f"{target}-unknown-elf", *flags, "-o", "input.o", "input.s")

layout = '''image app (.v = 0x1000) {
    anchor { *(.text.anchor) };
    rival { *(.text.rival) };
    .v = 0x1080;
    flex { *(.text.flex.*) };
    .v = 0x1200;
    control { *(.text.branch) };
}
'''
write("layout.x", layout)
base = [linker, "--verbose", "--model=cpus.xm", "-march=small-direct", "-e", "anchor", "--cache-trace-slack=0"]
def link(script, name, *extra, error=None):
    return run(*base, "-T", script, *extra, f"--print-cache-map={name}.map",
               "-o", f"{name}.elf", "input.o", error=error)

link("layout.x", "baseline")
run(*base, "-T", "layout.x", "-o", "plain.elf", "input.o")
assert (root / "plain.elf").read_bytes() == (root / "baseline.elf").read_bytes()
original = positions("baseline.map")
assert original[".text.flex.hot"] == hot
trace1 = steps("first", [0x1000, hot] * 40)
trace2 = steps("second", [0x1020, hot] * 8, runs=True)
traces = ["--cache-map=baseline.map", trace1, trace2]
stderr = link("layout.x", "refined", *traces)
assert "instruction cache (82 -> 18 misses)" in stderr, stderr
expected = original | {".text.flex.hot": hot + 32, ".text.flex.spare": hot}
assert positions("refined.map") == expected
link("layout.x", "repeat", *traces)
assert (root / "repeat.elf").read_bytes() == (root / "refined.elf").read_bytes()
# Without a map, the captures come from the link without them.
link("layout.x", "direct", trace1, trace2)
run(*base, "-T", "layout.x", trace1, trace2, "-o", "unmapped.elf", "input.o")
for name in ("direct", "unmapped"):
    assert (root / f"{name}.elf").read_bytes() == (root / "refined.elf").read_bytes()
assert (root / "direct.map").read_text() == (root / "refined.map").read_text()
# With a line of extra space nothing has to share the sets of the hot input.
stderr = link("layout.x", "roomy", *traces, "--cache-trace-slack=32")
assert "instruction cache (82 -> 4 misses)" in stderr, stderr
# Where the script has no room for it, the inputs move without extra space.
write("cramped.x", layout + 'assert(app.flex.size <= 0x40, "no room");\n')
stderr = link("cramped.x", "cramped", *traces, "--cache-trace-slack=32")
assert "with slack failed" in stderr and "instruction cache (82 -> 18 misses)" in stderr, stderr
assert positions("cramped.map") == expected
# With as much to gain in one order as in the other, only extra space helps.
# A note says that the script has none, without --verbose too.
quiet = [option for option in base if option != "--verbose"]
stderr = run(*quiet, "--cache-trace-slack=32", "-T", "cramped.x", "--cache-map=baseline.map",
             steps("full", [0x1000, hot, 0x1020, hot + 32] * 40), "--print-cache-map=full.map",
             "-o", "full.elf", "input.o")
assert positions("full.map") == original
assert stderr.count("cache placement keeps the order of 2 inputs in app.flex: no room") == 1, stderr
# A check that one description fails holds back only that one, and a note
# names it.
write("held.s", (".set noreorder\n" if mips else "") + section("held.hot", nop, "held") + section("held.spare", nop))
run(assembler, "-target", f"{target}-unknown-elf", *flags, "-o", "held.o", "held.s")
write("held.x", layout.replace("    control", "    held { *(.text.held.*) };\n    .v = 0x1300;\n    control") +
      'assert(held == 0x1200, "held stays");\n')
link("held.x", "unheld", "held.o")
both = steps("both", [0x1000, hot, 0x1200] * 40)
for slack in ("0", "32"):
    stderr = run(*quiet, f"--cache-trace-slack={slack}", "-T", "held.x",
                 "--cache-map=unheld.map", both, "--print-cache-map=held.map", "-o", "held.elf", "input.o", "held.o")
    placed = positions("held.map")
    assert placed[".text.held.hot"] == 0x1200 and placed[".text.flex.hot"] != hot, (slack, placed)
    assert stderr.count("keeps the order of 2 inputs in app.held: held stays") == 1, (slack, stderr)
# So it is for a map from a link without the check.
write("loose.x", (root / "held.x").read_text().split("assert(")[0])
link("loose.x", "loose", "held.o", "--cache-map=unheld.map", both, "--cache-trace-slack=32")
loose = positions("loose.map")
assert loose[".text.held.hot"] != 0x1200 and loose[".text.flex.hot"] != hot, loose
stderr = run(*quiet, "-T", "held.x", "--cache-map=loose.map", "--print-cache-map=tight.map", "-o", "tight.elf",
             "input.o", "held.o")
tight = positions("tight.map")
assert tight[".text.held.hot"] == 0x1200 and tight[".text.flex.hot"] == loose[".text.flex.hot"], (loose, tight)
assert stderr.count("the cache map does not fit app.held: held stays") == 1, stderr

# The room that the first of two descriptions leaves open stays open when a
# later link takes the places from the map.
write("two.x", layout.replace("*(.text.flex.*)", "*(.text.flex.*) *(.text.held.*)"))
link("two.x", "unplaced", "held.o")
assert positions("unplaced.map")[".text.held.hot"] == 0x10c0
stderr = link("two.x", "two", "held.o", "--cache-map=unplaced.map", "--cache-trace-slack=128",
              steps("twice", [0x1000, hot, 0x1020, 0x10c0] * 40))
assert "placing 2 inputs in app.flex with 128 bytes slack" in stderr and "failed" not in stderr, stderr
placed = positions("two.map")
assert max(placed[f".text.flex.{name}"] for name in ("hot", "spare")) + 32 < min(
    placed[f".text.held.{name}"] for name in ("hot", "spare")), placed
link("two.x", "again", "held.o", "--cache-map=two.map")
assert (root / "again.elf").read_bytes() == (root / "two.elf").read_bytes()

# Data goes to its places first. They keep their alignment when the code
# before them then changes its size.
def unit(kind, name, size, alignment):
    flags = "ax" if kind == "text" else "a"
    return f'.section .{kind}.step.{name},"{flags}",@progbits\n.balign {alignment}\n.space {size}\n'


write("steps.s", unit("text", "first", 36, 4) + unit("text", "second", 32, 32) + unit("text", "third", 36, 4) +
      unit("rodata", "hot", 16, 16) + unit("rodata", "spare", 16, 16) +
      '.section .rodata.rival,"a",@progbits\n.balign 16\n.space 16\n')
run(assembler, "-target", f"{target}-unknown-elf", *flags, "-o", "steps.o", "steps.s")
write("steps.x", """image app (.v = 0x1000) {
    anchor { *(.text.anchor) };
    .v = 0x1080;
    text { *(.text.step.*) };
    values { *(.rodata.step.*) };
    .v = 0x1200;
    rest { *(.text.rival) *(.text.flex.*) *(.text.branch) };
}
image other (.v = 0x2010) { rival { KEEP(*(.rodata.rival)); }; }
""")
link("steps.x", "unstepped", "steps.o")
before = positions("unstepped.map")
assert before[".text.step.first"] == 0x1080 and before[".rodata.step.hot"] == 0x1110, before
words = [0x40000201, 0x40000111] * 40
(root / "steps-data").write_bytes(struct.pack(f"<{len(words)}I", *words))
stderr = link("steps.x", "stepped", "steps.o", "--cache-map=unstepped.map", steps("steps-code", [0x1000, 0x1080] * 40),
              "--cache-trace=line:steps-data", "--cache-trace-slack=32")
after = positions("stepped.map")
assert after[".text.step.first"] % 128 and after[".rodata.step.hot"] % 128 != 0x10, (after, stderr)
assert "failed layout checks" not in stderr and "keeps the order" not in stderr, stderr
link("steps.x", "restepped", "steps.o", "--cache-map=stepped.map")
assert (root / "restepped.elf").read_bytes() == (root / "stepped.elf").read_bytes()

# An extra way eliminates the repeated conflict. A heavier secondary
# trace also vetoes the move, independently of the capture order.
stderr = link("layout.x", "assoc", *traces, "-march=small-assoc")
assert "instruction cache (4 -> 4 misses)" in stderr, stderr
veto = steps("veto", [0x1020, hot] * 60)
stderr = link("layout.x", "vetoed", "--cache-map=baseline.map", trace1, veto)
assert positions("vetoed.map") == original

# Three script barriers each keep the baseline order.
for case, script in (
    ("explicit", layout.replace("*(.text.flex.*)", "*(.text.flex.hot) *(.text.flex.spare)")),
    ("asserted", layout + 'assert(hot == 0x1080, "fixed entry");\n'),
    ("keep", layout.replace("*(.text.flex.*)", "KEEP(*(.text.flex.*))")),
):
    write(f"{case}.x", script)
    stderr = link(f"{case}.x", case, *traces)
    assert "instruction cache (82 -> 82 misses)" in stderr, stderr
    assert positions(f"{case}.map") == original

# The only profitable swap would overflow a real relocation.
write("reach.x", f'''image app (.v = 0x1000) {{
    control {{ *(.text.branch) }};
    .v = {far_anchor:#x};
    anchor {{ *(.text.anchor) *(.text.rival) }};
    .v = {far:#x};
    flex {{ *(.text.flex.*) }};
}}
''')
link("reach.x", "reach-baseline")
reach = steps("reach", [far_anchor, far] * 40)
stderr = link("reach.x", "reach-refined", "--cache-map=reach-baseline.map", reach)
assert "instruction cache (80 -> 80 misses)" in stderr, stderr
assert positions("reach-refined.map") == positions("reach-baseline.map")
# A map with this swap and another one: only the swap that breaks is left out.
write("swaps.x", (root / "reach.x").read_text().replace("*(.text.rival) };", "*(.text.rival) };\n    held { *(.text.held.*) };"))
link("swaps.x", "unswapped", "held.o")
places = positions("unswapped.map")
swap = {f".text.{group}.{a}": places[f".text.{group}.{b}"]
        for group in ("held", "flex") for a, b in (("hot", "spare"), ("spare", "hot"))}
lines = (root / "unswapped.map").read_text().splitlines()
for i, line in enumerate(lines[1:], 1):
    fields = line.split(" ")
    if line[0] not in "@=" and (name := shlex.split(line)[-1]) in swap:
        lines[i] = " ".join([f"{swap[name]:x}", *fields[1:3], "9", *fields[4:]])
write("swapped.map", "\n".join([*lines, ""]))
stderr = run(*quiet, "-T", "swaps.x", "--cache-map=swapped.map", "--print-cache-map=kept-swaps.map",
             "-o", "kept-swaps.elf", "input.o", "held.o")
kept = positions("kept-swaps.map")
assert kept == places | {name: at for name, at in swap.items() if ".held." in name}, (places, kept)
assert stderr.count("the cache map does not fit app.flex: ") == 1, stderr

# Named scope dispatch uses its own ELF and leaves the parent out of replay.
write("game.x", 'link layout ("layout.x");\noutput flat { sections(layout, "app.*"); }\n')
run(*base, "-T", "game.x", "--profile-link=layout", *traces,
    "--print-cache-map=scoped.map", "-o", "flat=flat.bin", "layout=input.o")
assert positions("scoped.map") == expected

# An address imported by another link scope is part of its interface.
write("consumer.s", (".set noreorder\n" if mips else "") + section("consumer", branch))
run(assembler, "-target", f"{target}-unknown-elf", *flags, "-o", "consumer.o", "consumer.s")
write("consumer.x", "image client (.v = 0x2000) { text { *(.text.consumer) }; }\n")
write("imports.x", '''link layout ("layout.x");
link caller [[imports(layout), entry(consumer)]] ("consumer.x");
output flat { sections(layout, "app.*"); }
''')
stderr = run(*base, "-T", "imports.x", "--profile-link=layout", *traces,
             "--print-cache-map=imported.map", "-o", "flat=imported.bin",
             "layout=input.o", "caller=consumer.o")
assert "instruction cache (82 -> 82 misses)" in stderr, stderr
assert positions("imported.map") == original

write("changed.map", (root / "baseline.map").read_text().replace(".text.flex.hot", ".text.missing"))
stderr = link("layout.x", "changed", "--cache-map=changed.map", trace1)
assert stderr.count("missing, ambiguous or changed") == 1
assert positions("changed.map") == original
(root / "data").write_bytes(struct.pack("<7I", 1 << 30, 2 << 30, 0xe2000000, 1 << 30,
                                       0xc2000000, 0xda000000, 1 << 30))
stderr = link("layout.x", "data-only", "--cache-map=baseline.map", "--cache-trace=line:data")
assert "data cache (2 -> 2 misses)" in stderr, stderr
(root / "short").write_bytes(b"\0\0\0")
link("layout.x", "short", "--cache-map=baseline.map", "--cache-trace=line:short", error="truncated capture")

# Data writes allocate lines too. Three distinct tags conflict even with
# two ways. The second data input can fill the gap before the hot one.
write("data.s", "".join(f'.section .data.{name},"aw",@progbits\n.byte {i}\n.space 15\n'
                        for i, name in enumerate(("left", "right", "flex.hot", "flex.cold"), 1)))
run(assembler, "-target", f"{target}-unknown-elf", *flags, "-o", "data.o", "data.s")
words = [0x40000200, 0x40000208, 0x80000210] * 40
(root / "stores").write_bytes(struct.pack(f"<{len(words)}I", *words))
gnu = """SECTIONS {
    .anchor 0x1000 : { *(.text.anchor) *(.text.rival) }
    .flex 0x1080 : { *(.text.flex.*) }
    .control 0x1200 : { *(.text.branch) }
    .left 0x2000 : { *(.data.left) }
    .right 0x2080 : { *(.data.right) }
    .objects 0x2100 : { *(.data.flex.*) }
}
"""
image = layout + """image objects (.v = 0x2000) {
    left { *(.data.left) };
    .v = 0x2080;
    right { *(.data.right) };
    .v = 0x2100;
    values { *(.data.flex.*) };
}
"""
for dialect, script in (("gnu", gnu), ("image", image)):
    path = dialect + ".x"
    write(path, script)
    link(path, dialect, "data.o")
    captures = [f"--cache-map={dialect}.map", trace1, "--cache-trace=line:stores"]
    for cpu in ("small-direct", "small-assoc"):
        dst = dialect + cpu
        stderr = link(path, dst, "data.o", *captures, "-march=" + cpu, "--cache-trace-slack=0")
        assert positions(dst + ".map")[".data.flex.hot"] == 0x2110, stderr
        assert positions(dst + ".map")[".text.flex.hot"] == hot + (32 if cpu == "small-direct" else 0)
        assert "data cache (120 -> " in stderr, stderr
        # The map of a placed image gives the same image without traces.
        link(path, "kept", "data.o", f"--cache-map={dst}.map", "-march=" + cpu)
        assert (root / "kept.elf").read_bytes() == (root / (dst + ".elf")).read_bytes()
        assert (root / "kept.map").read_bytes() == (root / (dst + ".map")).read_bytes()
    constrained = script.replace("*(.data.left)", "KEEP(*(.data.left))").replace(
        "*(.data.right)", "KEEP(*(.data.right))")
    if dialect == "image":
        # The output that ends at an address takes its extra space below.
        write(path, constrained.replace("values {", "[[end_at(0x2140)]] values {"))
        link(path, "ending", "data.o")
        assert positions("ending.map")[".data.flex.hot"] == 0x2120
        words = [0x40000202, 0x4000020a, 0x80000212] * 40
        (root / "ending").write_bytes(struct.pack(f"<{len(words)}I", *words))
        for slack in (32, 128):
            link(path, "ending-placed", "data.o", "--cache-map=ending.map", "--cache-trace=line:ending",
                 f"--cache-trace-slack={slack}")
            assert positions("ending-placed.map")[".data.flex.hot"] % 128 != 0x20
            link(path, "kept", "data.o", "--cache-map=ending-placed.map")
            assert (root / "kept.elf").read_bytes() == (root / "ending-placed.elf").read_bytes(), slack
    write(path, constrained)
    stderr = link(path, "gap", "data.o", captures[0], captures[2], "--cache-trace-slack=32")
    assert positions("gap.map")[".data.flex.hot"] != 0x2100, stderr
    link(path, "kept", "data.o", "--cache-map=gap.map")
    assert (root / "kept.elf").read_bytes() == (root / "gap.elf").read_bytes()

    # One description can collect both kinds.
    mixed = script.replace("*(.text.flex.*)", "*(.text.flex.*) *(.data.flex.*)")
    write(path, mixed)
    link(path, dialect + "-original", "data.o")
    words = [0x40000204, 0x8000010c] * 40
    (root / "mixed").write_bytes(struct.pack(f"<{len(words)}I", *words))
    name = dialect + "-mixed"
    stderr = link(path, name, "data.o", f"--cache-map={dialect}-original.map", trace1, "--cache-trace=line:mixed")
    placed = positions(name + ".map")
    assert placed[".text.flex.hot"] == hot + 32 and placed[".data.flex.hot"] == 0x10d0, stderr
    link(path, "kept", "data.o", f"--cache-map={name}.map")
    assert (root / "kept.elf").read_bytes() == (root / (name + ".elf")).read_bytes()

# A processor segment maps the captured memory. The map and the traces may
# be compressed.
segment = 0x80000000 if mips else 0x40000000
write("mapped.x", layout.replace(".v = 0x1", f".v = {segment + 0x1000:#x} + 0x"))
link("mapped.x", "mapped")
assert positions("mapped.map")[".text.flex.hot"] == segment + hot
for name in ("mapped.map", "first"):
    (root / (name + ".gz")).write_bytes(gzip.compress((root / name).read_bytes()))
link("mapped.x", "mapped-placed", "--cache-map=mapped.map.gz", trace1 + ".gz")
assert positions("mapped-placed.map")[".text.flex.hot"] == segment + hot + 32

# Images that share an address: a capture names the one it had in memory,
# and each is placed by its own captures. No capture names `three`.
write("overlays.s", (".set noreorder\n" if mips else "") + "".join(
    section(f"{image}.{part}", nop, f"{image}_{part}") for image in ("one", "two", "three") for part in ("a", "b")))
run(assembler, "-target", f"{target}-unknown-elf", *flags, "-o", "overlays.o", "overlays.s")
write("overlays.x", """image main (.v = 0x1000) { text { *(.text.anchor) }; rest { *input.o(.text.*) }; }
image one (.v = 0x2000) { text { *(.text.one.*) }; }
image two (.v = 0x2000) { text { *(.text.two.*) }; }
image three (.v = 0x2000) { text { *(.text.three.*) }; }
""")
def overlays(name, *extra):
    stderr = link("overlays.x", name, "overlays.o", *extra)
    return {key[6:]: at for key, at in positions(name + ".map").items()
            if key[6:].startswith(("one", "two", "three"))}, stderr


start, _ = overlays("shared")
assert start == {f"{image}.{part}": at for image in ("one", "two", "three") for part, at in (("a", 0x2000), ("b", 0x2020))}, start
scenes = [steps("scene1", [0x1000, 0x2000] * 40), steps("scene2", [0x1000, 0x2020] * 40)]
assert overlays("unnamed", "--cache-map=shared.map", *scenes)[0] == start
placed, stderr = overlays("named", "--cache-map=shared.map", scenes[0] + ",images=main:one", scenes[1] + ",images=two")
assert placed == start | {"one.a": 0x2020, "one.b": 0x2000}, placed
assert "instruction cache (82 -> 4 misses)" in stderr and "scene1 (80 -> 2 misses)" in stderr, stderr
# Without `images`, or with the wrong image, the second scene would conflict.
placed, stderr = overlays("wrong", "--cache-map=shared.map", scenes[0] + ",images=two")
assert placed == start | {"two.a": 0x2020, "two.b": 0x2000}, placed
link("overlays.x", "typo", "overlays.o", "--cache-map=shared.map", scenes[0] + ",images=four", error="image 'four'")

# Later builds, in other directories too, keep the places. A section that
# grew moves aside only when a visited one follows it, a visited section
# without room takes the same sets in another period, and new ones fill gaps.
def build(directory, sizes):
    (root / directory).mkdir(exist_ok=True)
    text = ".set noreorder\n" if mips else ""
    for name, size in sizes.items():
        text += f'.section .text.{name},"ax",@progbits\n.globl {name}\n{name}:\n{nop}\n.space {size - 4}\n'
    write(directory + "/later.s", text)
    run(assembler, "-target", f"{target}-unknown-elf", *flags, "-o", directory + "/later.o", directory + "/later.s")
    return directory + "/later.o"


write("later.x", "image app (.v = 0x1000) { text { *(.text.*) }; }\n")
later = [linker, "--model=cpus.xm", "-march=small-direct", "-e", "start", "-T", "later.x"]
sizes = {"start": 32, "a": 32, "pad": 32, "b": 64, "cold1": 32, "cold2": 64, "cold3": 32}
fields = [f'{0x1000 + at:x} {size:x} 0 {visits:x} 0 "debug/later.o" ".text.{name}"' for name, at, size, visits in (
    ("start", 0, 32, 9), ("a", 32, 32, 8), ("pad", 64, 32, 0), ("b", 96, 64, 7), ("cold1", 160, 32, 0),
    ("cold2", 192, 64, 0), ("cold3", 256, 32, 0))]
write("later.map", "\n".join(["cache-map 1", *fields, ""]))
def places(directory, changes):
    run(*later, "--cache-map=later.map", "--print-cache-map=now.map", "-o", "now.elf",
        build(directory, sizes | changes))
    return {name[6:]: at - 0x1000 for name, at in positions("now.map").items() if name.startswith(".text.")}


same = {"start": 0, "a": 32, "pad": 64, "b": 96, "cold1": 160, "cold2": 192, "cold3": 256}
assert places("debug", {}) == same
# `pad` gives way to `a`, and nothing is left open.
now = places("final", {"a": 64})
assert {name: now[name] for name in ("start", "a", "b")} == {"start": 0, "a": 32, "b": 96}, now
assert max(now.values()) == now["cold3"] == sum(sizes.values()), now
# `a` keeps its set, and other sections fill the room it left.
now = places("final", {"a": 96, "new": 32})
assert now["start"] == 0 and now["b"] == 96 and now["a"] == 160, now
assert {32, 64} < set(now.values()), now
