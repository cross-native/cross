# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""selected_addresses.py CC CXX LEVEL ARCH DIRECTORY: no instruction between a test and the conditional move that reads it changes the flags, and the program computes what it should."""

import re
import subprocess
import sys
from pathlib import Path

cc, cxx, level, arch, directory = sys.argv[1:]
out = Path(directory)
out.mkdir(parents=True, exist_ok=True)
source = Path(__file__).with_suffix(".x")
options = [cc, "-target", "x86_64-unknown-linux-gnu", f"-march={arch}", level, "-fPIC", source]
strides = [int(n) for n in re.findall(r"ROWS\((\d+)\)", source.read_text())]

text = subprocess.run([*options, "-S", "-o", "-"], check=True, capture_output=True, text=True).stdout
bodies = dict(re.findall(r"(?ms)^(pick\d+|count):$(.*?)^\.size", text))
assert len(bodies) == len(strides) + 1, sorted(bodies)
selects = 0
for name, body in bodies.items():
    tested = None
    for line in body.splitlines():
        word = line.split()[0] if line.strip() else ""
        if re.match(r"(test|cmp)[bwlq]", word):
            tested = line
        elif word.startswith("cmov"):
            assert tested, f"{name}: a conditional move without its test\n{body}"
            selects += 1
        elif re.match(r"(imul|sh[lr]|sa[lr]|add|sub|and|or|xor|neg|inc|dec)[bwlq]?$", word):
            tested = None
if level in ("-O2", "-O3"):
    assert selects == len(bodies), text

    # Both failed guards and a partial last vector enter this loop.
    # Two byte accesses, two cursor steps, a decrement and its branch.
    copy = text.split("\nrepeat:\n", 1)[1].split(".size")[0]
    assert re.search(r"%[xy]mm", copy), copy
    tails = []
    for edge in re.finditer(r"(?m)^\s*jne\s+(\S+)$", copy):
        label = edge[1] + ":\n"
        prefix = copy[:edge.start()]
        if label not in prefix:
            continue
        path = [row.strip() for row in prefix.rsplit(label, 1)[1].splitlines()
                if row.strip() and not row.strip().startswith(".")]
        if any(row.startswith("movb") for row in path):
            tails.append(path)
    assert any(len(path) <= 5 and path[-1].startswith(("subl", "decl")) for path in tails), copy

if level == "-O2":
    scalar = subprocess.run([*options, "-fno-tree-loop-vectorize", "-S", "-o", "-"], check=True, capture_output=True, text=True).stdout
    repeat = scalar.split("\nrepeat:\n", 1)[1].split(".size")[0]
    assert "leaq" not in repeat

driver = "#include <cstdint>\n"
for n in strides:
    driver += f'extern "C" int64_t pick{n}(const int64_t*, int, int64_t, int64_t);\n'
driver += '''extern "C" int64_t count(int, int64_t, int64_t);
extern "C" unsigned char *repeat(unsigned char*, const unsigned char*, uint32_t);
static int64_t rows[4 * 32];
int main() {
    unsigned char data[35] = {3, 5, 9};
    if (repeat(data + 3, data, 32) != data + 35) return 120;
    for (int i = 3; i < 35; ++i) if (data[i] != data[i % 3]) return 121;
    if (repeat(data, data, 0) != data) return 122;
    unsigned char output[100] = {};
    for (int i = 0; i < 48; ++i) output[i] = i + 1;
    for (unsigned n = 1; n <= 48; ++n) {
        if (repeat(output+48, output, n) != output+48+n) return 123;
        for (unsigned i = 0; i < n; ++i) if (output[48+i] != i+1) return 124;
        if (output[48+n]) return 125;
    }
    for (int i = 0; i < 4 * 32; ++i) rows[i] = i * 1000003LL;
    int64_t total = 0;
    for (int i = 0; i < 4; ++i) {
        const int64_t a = 5000000000LL + i, b = -7LL * i - 1, chosen = i & 2 ? a : b;
        total += chosen;
        if (count(i, a, b) != total) return 100 + i;
'''
for n in strides:
    driver += f"        if (pick{n}(rows, i, a, b) != rows[(3 - i) * {n} + {n - 1}] * 3 + chosen - i + 1) return {n};\n"
driver += "    }\n}\n"
(out / "driver.cpp").write_text(driver)
subprocess.run([*options, "-c", "-o", out / "selected.o"], check=True)
subprocess.run([cxx, out / "driver.cpp", out / "selected.o", "-o", out / "selected"], check=True)
result = subprocess.run([out / "selected"]).returncode
assert result == 0, f"wrong result {result}"
