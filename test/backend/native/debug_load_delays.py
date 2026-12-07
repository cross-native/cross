# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""R3000 load-delay donors keep their source rows, locations and frame rules."""
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

from debug_invariance import code_lines

cc, issued_test, directory = sys.argv[1:]
subprocess.run([issued_test], check=True)
dump = shutil.which("llvm-dwarfdump")
if not dump:
    sys.exit(77)
tests = Path(__file__).resolve().parents[2]


def words(assembly, name):
    body = assembly.split(f".ent {name}\n", 1)[1].split(f".end {name}\n", 1)[0]
    result = []
    row = None
    labels = []
    for line in body.splitlines():
        if line.startswith(".loc "):
            row = tuple(map(int, line.split()[2:4]))
        elif line.startswith(".Lcross.debug.") and line.endswith(":"):
            labels.append(line[:-1])
        elif match := re.match(r"\t([a-z][\w.]*)\b", line):
            result.append((match[1], row, labels))
            labels = []
    return result


def check_fill(text, source, name, ops, tokens, locations):
    line_no, line = next((n, line) for n, line in enumerate(source.read_text().splitlines(), 1)
                         if all(token in line for token in tokens))
    issued = words(text, name)
    for i in range(len(issued) - 2):
        group = issued[i:i + 3]
        if [op for op, _, _ in group] != ops:
            continue
        expect = [(line_no, line.index(token) + 1) for token in tokens]
        if [row for _, row, _ in group] == expect:
            if locations:
                # A variable or scope range starts or ends at the integer donor.
                assert any(text.count(label + "\n") or ("-" + label) in text
                           for label in group[1][2]), (name, group)
            return
    raise AssertionError((name, ops, tokens, issued))


def check_index(obj, source):
    # The increment has overwritten the old index at the multiply's PC.
    # The index still occupies that register at the preceding load.
    line_no, line = next((n, line) for n, line in enumerate(source.read_text().splitlines(), 1)
                         if "values[i] * *weight" in line)
    lines = subprocess.check_output([dump, "--debug-line", obj], text=True)
    rows = [(int(pc, 16), int(column)) for pc, number, column in
            re.findall(r"^(0x[0-9a-f]+)\s+(\d+)\s+(\d+)", lines, re.M) if int(number) == line_no]
    multiply = next(pc for ((prior, col), (pc, next_col)) in zip(rows, rows[1:])
                    if col == line.index("++i") + 1 and next_col == line.index("* *weight") + 1 and pc == prior + 4)
    info = subprocess.check_output([dump, "--name=weight_with_room", "--show-children", obj], text=True)
    index = re.search(r'DW_AT_name\s+\("i"\)(.*?)(?:\n\n|\Z)', info, re.S)
    assert index, info
    ranges = [(int(a, 16), int(b, 16)) for a, b in
              re.findall(r"\[(0x[0-9a-f]+), (0x[0-9a-f]+)\): DW_OP_reg", index[1])]
    assert any(a <= multiply - 8 < b for a, b in ranges), (multiply, ranges)
    assert not any(a <= multiply < b for a, b in ranges), (multiply, ranges)


Path(directory).mkdir(exist_ok=True, parents=True)
with tempfile.TemporaryDirectory(dir=directory) as tmp:
    work = Path(tmp)
    model = work / "parts.xm"
    model.write_text("".join(
        f'debug "{part}" {{ format = "dwarf"; lines = {lines}; frames = {frames}; '
        'variables = false; types = false; }\n'
        for part, lines, frames in (("lines", "true", "false"), ("frames", "false", "true"))))
    for opt in ("-O2", "-O3"):
        for fixture in ("middle/load_motion.x", "backend/native/frame_slot_addresses.x"):
            source = tests / fixture
            flags = [cc, "-mprofile=r3000-o32", opt, "-ffp-contract=off", f"--model={model}"]
            for extra in ([], ["-funwind-tables"], ["-fasynchronous-unwind-tables"], ["-fprofile-sample-capture"]):
                plain = subprocess.check_output([*flags, *extra, "-S", source, "-o", "-"])
                for mode in ("-g", "-g=dwarf-lines", "-g=lines", "-g=frames"):
                    debug = subprocess.check_output([*flags, *extra, mode, "-S", source, "-o", "-"])
                    assert code_lines(plain) == code_lines(debug), (fixture, opt, extra, mode)
                    if extra or mode == "-g=frames":
                        continue
                    text = debug.decode()
                    if source.name == "load_motion.x":
                        check_fill(text, source, "weight_with_room", ["lwc1", "addiu", "mul.s"],
                                   ["values[i]", "++i", "* *weight"], mode == "-g")
                    else:
                        check_fill(text, source, "local_fields", ["lwc1", "addu", "cvt.d.s"],
                                   ["weight;", "+ entry.contents.words", "(u32)entry.contents.weight"], False)
            obj = work / "debug.o"
            subprocess.run([*flags, "-g", "-c", source, "-o", obj], check=True)
            subprocess.run([dump, "--verify", obj], check=True)
            if source.name == "load_motion.x":
                check_index(obj, source)
        # Multiple compile units encode their own address advances between
        # row labels. Moving pre-serialized labels could reverse a delta.
        peer = work / "peer.x"
        peer.write_text("global u32 peer_value() { return 1u32; }\n")
        obj = work / "groups.o"
        subprocess.run([*flags, "-g", "-c", f"loop={tests / 'middle/load_motion.x'}",
                        f"peer={peer}", "-o", obj], check=True)
        subprocess.run([dump, "--verify", obj], check=True)
