# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Equal counters share one register; one that only counts runs to zero; the
odd pass behind a loop that takes two at once is no loop."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
flags, one, back = {
    "x86_64": (["-target", "x86_64-unknown-linux-gnu"], r"\tadd[lq]\s+\$1, |\tlea[lq]\s+1\(", r"\tj\w+\s+(\S+)"),
    "aarch64": (["-target", "aarch64-none-elf"], r"\tadd [wx]\d+, [wx]\d+, #1\n", r"\t(?:b\.?\w*|cbn?z \w+,|tbn?z .*,) (\.L\S+)"),
    "mips": (["-target", "mipsel-unknown-linux-gnu"], r"\taddiu\t[^,]+,[^,]+,1\n", r"\tb\w*\t(?:.*,)?(\.L\S+)"),
    "powerpc": (["-target", "powerpc-unknown-linux-gnu"], r"\taddi [^,]+,[^,]+,1\n", r"\tb\w* (?:.*,)?(\.L\S+)"),
}[arch]


def body(name, *options):
    text = subprocess.check_output([cc, *flags, "-O2", *options, "-S", source, "-o", "-"], text=True)
    return re.search(rf"^{name}:\n(.*?)^\.(?:end|size) {name}\b", text, re.M | re.S)[1]


def loops(text):
    """The code between each label and a later branch back to it."""
    return [text[text.index(m[1] + ":"):m.end()] for m in re.finditer(back, text)
            if f"{m[1]}:" in text[:m.start()]]


walk = body("walk")
assert len(re.findall(one, walk)) == 1, walk

# Without the option the two counters stay.
assert len(re.findall(one, body("walk", "-fno-ivopts"))) > 1

# Two words per pass leave at most one over.
if arch == "mips":
    text = body("expand")
    assert len(loops(text)) == 1, text

# A signed counter hinders no unrolling.
text = body("expand_signed", "-fno-tree-loop-vectorize")
load = {"x86_64": r"\tmovzbl", "aarch64": r"\tldu?rb ", "mips": r"\tlbu\t", "powerpc": r"\tlbzu? "}[arch]
assert len(re.findall(load, text)) > 2, text

# An unrolled loop over records steps a pointer, and where a register counts
# its passes it has no other counter.
if arch in ("x86_64", "powerpc"):
    text = max(loops(body("fields", "-fno-tree-loop-vectorize")), key=lambda text: text.count("("))
    assert text.count("(") == 4 and not re.search(r"\tshl|\tlea|\tcmp", text), text
    assert arch != "powerpc" or ("bdnz" in text and "addi" not in text), text

# The counter tests itself for zero.
if arch in ("x86_64", "aarch64"):
    text = loops(body("expand_signed", "-fno-tree-loop-vectorize", "-fno-unroll-loops"))[-1]
    down = r"\tsub[lq]\s+\$1, .*\n(?:.*:\n)*\tjne" if arch == "x86_64" else r"\tcbnz "
    assert re.search(down, text) and "cmp" not in text, text
