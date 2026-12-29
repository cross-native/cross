# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Signs and orders compile to the target's shortest comparisons."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
FLAGS = {
    "x86_64": ["-target", "x86_64-unknown-linux-gnu"],
    "aarch64": ["-target", "aarch64-unknown-linux-gnu"],
    "arm": ["-target", "armv7-none-eabi"],
    "mips": ["-target", "mips-unknown-linux-gnu", "-march=mips32r2"],
    "powerpc": ["-target", "powerpc-unknown-linux-gnu"],
}


def bodies(*flags):
    text = subprocess.check_output([cc, *FLAGS[arch], "-S", *flags, "-fno-merge-functions", "-fno-merge-function-tails", source, "-o", "-"], text=True)
    return {name: body for name, body in re.findall(r"^([a-z]\w*):\n(.*?)^(?:\.end|\.size)", text, re.M | re.S)}


def words(body):
    """The mnemonics of a function."""
    return [m for m in re.findall(r"^\t([a-z][\w.]*)", re.sub(r"^\t\.word\s\S+\s*# ", "\t", body, flags=re.M), re.M)]


# No shift or mask isolates the sign that a comparison with zero tests.
ISOLATES = {"x86_64": r"sh?[ra]r|and|2147483648", "aarch64": r"\blsr|\basr|\band\b", "arm": r"\blsr|\basr|\band|\btst",
            "mips": r"\bsrl|\bsra|\band|\blui", "powerpc": r"rlwinm|srawi|and"}
SIGNS = "clear_shift set_shift set_one clear_mask set_mask set_copies clear_wide set_wide negative".split()
# One loop counts down on the flags of its subtraction, or on none.
AGAIN = {"x86_64": r"test|cmp", "aarch64": r"cmp", "arm": r"cmp", "mips": r"slt", "powerpc": r"cmp"}

for level in ("-O2", "-Os"):
    code = bodies(level)
    for name in SIGNS:
        assert not re.search(ISOLATES[arch], code[name]), (level, name, code[name])
    # An order with zero of a value without a sign reads equality, for both
    # words of a wide one at once.
    for name in "wzero_gt wzero_le wone_lt wone_ge uzero_gt uzero_le uone_lt uone_ge".split():
        body = code["pick_" + name]
        ordered = {"x86_64": r"cmov(?!n?e)", "aarch64": r", (?!eq|ne)\w\w$", "arm": r"mov(?!eq|ne)\w\w\b",
                   "mips": r"slt", "powerpc": r"bc (12|4),[01],"}[arch]
        assert not re.search(ordered, body, re.M), (level, name, body)
        if name[0] == "u" and arch in ("arm", "mips", "powerpc"):
            assert {"arm": "orrs", "mips": "or", "powerpc": "or."}[arch] in words(body), (level, name, body)
            assert not any(w.startswith(("cmp", "slt")) for w in words(body)), (level, name, body)
    for name in "some_byte no_half some_high no_field".split():
        # A field needs no instruction of its own, except on AArch64 and MIPS.
        single = {"x86_64": 1 + (name in ("some_high", "no_field")), "aarch64": 2, "arm": 1 + (name == "no_field"),
                  "mips": 2, "powerpc": 1}[arch]
        tests = [w for w in words(code[name]) if re.match(r"test|cmp|tst|shr|sar|and|uxt|ubfx|lsr|lsl|srl|rlwinm|ext", w)]
        assert len(tests) <= single, (level, name, code[name])
    if arch in ("arm", "mips", "powerpc"):
        # The high word alone decides.
        for name in "negative negative_value above_word minus_gt minus_le word_gt next_lt five_ge uword_le unext_ge".split():
            tests = [w for w in words(code[name]) if re.match(r"cmp|slt|xor$", w)]
            assert len(tests) <= 1, (level, name, code[name])
    if arch == "arm":
        for name in "less_signed greater_signed least_signed most_signed larger_signed nine_lt nine_gt".split():
            body = words(code[name])
            assert "sbcs" in body and "eor" not in body and body.count("cmp") == 1, (level, name, code[name])
        assert words(code["twice"])[:2] == ["adds", "adc"], code["twice"]
    if arch == "powerpc":
        assert words(code["twice"])[:2] == ["addc", "adde"], code["twice"]
        # Either word of a constant is an immediate.
        for name in "nine_lt pick_nine_gt unine_ge pick_unine_le".split():
            tests = [w for w in words(code[name]) if w.startswith("cmp")]
            assert len(tests) == 2 and tests[1] == "cmplwi" and tests[0].endswith("wi"), (level, name, code[name])
    if arch == "mips":
        for name in "less_signed greater_signed larger_signed less_unsigned nine_lt pick_nine_gt".split():
            body = words(code[name])
            assert {"movn", "movz"} & set(body) and not {"and", "or", "xori"} & set(body), (level, name, code[name])

code = bodies("-O2")
if arch == "arm":
    loop = words(re.search(r"ble.*?bne", code["reduce"], re.S)[0])
    assert "cmp" not in loop and "sbcs" in loop and "adc" in loop, loop
last = words(code["count_down"].rsplit("bdnz" if arch == "powerpc" else "xor" if arch in ("x86_64", "mips") else "eor", 1)[1])
assert not any(re.match(AGAIN[arch], word) for word in last), code["count_down"]
