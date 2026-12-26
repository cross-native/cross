# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""named_operands.py CC SOURCE: at -O2 an instruction names the global, constant or address that only it reads, and position-independent code names none absolutely."""

import re
import subprocess
import sys

cc, source = sys.argv[1:]


def bodies(*options):
    text = subprocess.run([cc, "-S", "-target", "x86_64-unknown-linux-gnu", "-O2", "-fno-eval-calls",
                           *options, source, "-o", "-"], check=True, capture_output=True, text=True).stdout
    text = re.sub(r"__cross_static_\d+_", "", text)
    return text, dict(re.findall(r"(?ms)^(\w+):$(.*?)^\.size", text))


def expect(code, name, wanted=(), unwanted=()):
    for pattern in wanted:
        assert re.search(pattern, code[name]), f"{name} lacks {pattern}\n{code[name]}"
    for pattern in unwanted:
        assert not re.search(pattern, code[name]), f"{name} has {pattern}\n{code[name]}"


_, code = bodies()
loads = r"\bmovss\s+[^%]"
# When the argument and result share XMM0, both reads can fold.
# With distinct endpoints the load can also start the result in XMM0.
_, sysv = bodies("-mabi=sysv_abi")
literal = r"subss\s+\.L\S+float\S*\(%rip\)"
expect(sysv, "gain", [r"mulss\s+weights\+12\(%rip\)", literal], [loads])
expect(code, "gain", [r"\bmulss\b", r"(?:mulss|movss)\s+weights\+12\(%rip\)", literal], [r"\bmovaps\b"])
# The store may write what was read before it.
expect(code, "kept", [r"(?s)movss\s+weights\+8\(%rip\).*movss\s+%\w+, 0\("])
expect(code, "kept_sum", [r"(?s)movl\s+words\+36\(%rip\).*movl\s+%\w+, 0\("])
address = r"\$\w+, %"
expect(code, "cell", [r"movl\s+words-4\(,%\w+,4\)", r"subl\s+words\+8\(%rip\)"], [address])
expect(code, "guarded", [r"cmpl\s+words\+28\(%rip\)", r"movl\s+words\(,%\w+,4\)"], [r"\$words"])
expect(code, "mark", [r"movl\s+\$0, ", r"addl\s+\$3, ", r"movl\s+\$3217031168, items\+88\(%rip\)"], [r"xmm"])
expect(code, "link", [r"movq\s+\$items\+120, items\+64\(%rip\)", r"movq\s+\$hit, items\+72\(%rip\)",
                      r"movq\s+\$words\+20, where\(%rip\)"], [r"\blea"])
expect(code, "starts", [r"cmpq\s+\$words, "])
# Two jumps decide the equality of floats, one of them for unordered ones.
for name in ("same", "differs", "find"):
    expect(code, name, [r"\bjp\b"], [r"\bset"])
expect(code, "differs", [r"ucomisd\s+0\("])
for name in ("minus", "minus_wide", "size_of", "size_of_wide", "sign_of", "sign_of_wide"):
    expect(code, name, [r"(?:xor|and)p[sd]\s+\.L\S+vector\S*\(%rip\)"], [r"\bmov[dlq]\b", r"movabs"])
expect(code, "turned", [r"movswl\s+12\(", r"cvtsi2ssl\s+16\("], [r"cvtsi2ssq"])
assert len(re.findall(r"xorps", code["turned"])) == 4, code["turned"]
expect(code, "updates", [r"orw\s+\$32784, flags\(%rip\)", r"subb\s+\$1, small\(%rip\)",
                         r"xorq\s+\$255, longs\+8\(%rip\)"])
expect(code, "constants", [r"movl\s+\$1065353216, ", r"movl\s+\$2147483648, ", r"movq\s+\$0, wide\+16\(%rip\)"],
       [r"xorp"])
assert len(re.findall(r"port\(%rip\)", code["twice"])) == 2, code["twice"]
expect(code, "across", [r"mulss\s+\d+\(%rsp\)"])

names = r"(?:items|words|weights|wide|longs|flags|small|counter|where|port|calls)"
text, _ = bodies("-fPIC")
assert not re.search(rf"\${names}\b|\b{names}[-+\d]*\(,|\b{names}[-+\d]*\(%(?!rip)", text), text
_, plain = bodies("-mabi=sysv_abi", "-fno-fold-memory-operands")
expect(plain, "gain", [loads])
