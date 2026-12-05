# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise cache replay, move selection and final image constraints."""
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
        assert next(stream).strip() == "icache-map 1 0"
        rows = [shlex.split(line) for line in stream]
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
    return f"--icache-trace={'run' if runs else 'line'}:{name}"


write("cpus.xm", "\n".join(
    f'''cpu "{name}" {{
    architecture = "{target}";
    cache "l1i" {{ level = 1; kind = "instruction"; size = {size}; line = 32; ways = {ways}; replacement = "lru"; }}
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
base = [linker, "--model=cpus.xm", "-march=small-direct", "-e", "anchor"]
def link(script, name, *extra, error=None):
    return run(*base, "-T", script, *extra, f"--print-icache-map={name}.map",
               "-o", f"{name}.elf", "input.o", error=error)

link("layout.x", "baseline")
original = positions("baseline.map")
assert original[".text.flex.hot"] == hot
trace1 = steps("first", [0x1000, hot] * 40)
trace2 = steps("second", [0x1020, hot] * 8, runs=True)
traces = ["--icache-map=baseline.map", trace1, trace2]
stderr = link("layout.x", "refined", *traces)
assert "accepted 1 moves (82 -> 18 misses)" in stderr, stderr
expected = original | {".text.flex.hot": hot + 32, ".text.flex.spare": hot}
assert positions("refined.map") == expected
link("layout.x", "repeat", *traces)
assert (root / "repeat.elf").read_bytes() == (root / "refined.elf").read_bytes()

# An extra way eliminates the repeated conflict. A heavier secondary
# trace also vetoes the move, independently of the capture order.
stderr = link("layout.x", "assoc", *traces, "-march=small-assoc")
assert "accepted 0 moves (4 -> 4 misses)" in stderr, stderr
veto = steps("veto", [0x1020, hot] * 60)
stderr = link("layout.x", "vetoed", "--icache-map=baseline.map", trace1, veto)
assert "accepted 0 moves" in stderr, stderr

# Three script barriers each keep the baseline order.
for case, script in (
    ("explicit", layout.replace("*(.text.flex.*)", "*(.text.flex.hot) *(.text.flex.spare)")),
    ("asserted", layout + 'assert(hot == 0x1080, "fixed entry");\n'),
    ("keep", layout.replace("*(.text.flex.*)", "KEEP(*(.text.flex.*))")),
):
    write(f"{case}.x", script)
    stderr = link(f"{case}.x", case, *traces)
    assert "accepted 0 moves" in stderr, stderr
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
stderr = link("reach.x", "reach-refined", "--icache-map=reach-baseline.map", reach)
assert "accepted 0 moves (80 -> 80 misses)" in stderr, stderr
assert positions("reach-refined.map") == positions("reach-baseline.map")

# Named scope dispatch uses its own ELF and leaves the parent out of replay.
write("game.x", 'link layout ("layout.x");\noutput flat { sections(layout, "app.*"); }\n')
run(*base, "-T", "game.x", "--profile-link=layout", *traces,
    "--print-icache-map=scoped.map", "-o", "flat=flat.bin", "layout=input.o")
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
             "--print-icache-map=imported.map", "-o", "flat=imported.bin",
             "layout=input.o", "caller=consumer.o")
assert "accepted 0 moves" in stderr, stderr
assert positions("imported.map") == original

write("changed.map", (root / "baseline.map").read_text().replace(".text.flex.hot", ".text.missing"))
link("layout.x", "changed", "--icache-map=changed.map", trace1, error="missing, ambiguous or changed")
(root / "short").write_bytes(b"\0\0\0")
link("layout.x", "short", "--icache-map=baseline.map", "--icache-trace=line:short", error="truncated capture")
