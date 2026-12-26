# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the physical operands and execute them with independent callers."""
from pathlib import Path
import re
import subprocess
import sys

cc, cxx, path = sys.argv[1:]
out = Path(path)
out.mkdir(parents=True, exist_ok=True)
source = Path(__file__).with_suffix(".x")
args = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-fcheck-machine-writes"]


def assembly(*flags):
    return subprocess.check_output([*args, *flags, "-S", source, "-o", "-"], text=True)


def body(text, name):
    return text.split(f"\n{name}:\n", 1)[1].split(f"\n.size {name},", 1)[0]


for level in ("-Os", "-Oz", "-O2", "-O3"):
    code = assembly(level)
    if level in ("-Os", "-Oz"):
        assert re.search(r"\taddw\s+%\w+, .*\(%", body(code, "add_word")), body(code, "add_word")
        assert not re.search(r"\taddw\s+%\w+, .*\(%", body(code, "sum_word")), body(code, "sum_word")
    assert "andl" in body(code, "low_mask"), body(code, "low_mask")
    for name, op in (("signed_below", "cmpb"), ("above_word", "cmpw"), ("add_three", "addw")):
        assert re.search(rf"\t{op}\s+[^\n]*\(%", body(code, name)), body(code, name)
    for name, literal in (("stack_test", 0), ("stack_cmp", 31)):
        if literal == 0 and level in ("-O2", "-O3"):
            continue
        assert re.search(rf"\tcmpl\s+\${literal}, .*\(%rsp\)", body(code, name)), body(code, name)
    obj = out / (level[1:] + ".o")
    subprocess.run([*args, level, "-g", "-c", source, "-o", obj], check=True)
    exe = obj.with_suffix("")
    subprocess.run([cxx, "-no-pie", source.with_suffix(".cpp"), obj, "-o", exe], check=True)
    subprocess.run([exe], check=True)
    for name, op in (("stamp", "movb"), ("match", "cmpw"), ("equal_byte", "cmpb"),
                     ("match_long", "cmpl"), ("has_bit", "testb"), ("has_word_bit", "testw"),
                     ("advance", "addq"), ("retreat", "subq"), ("keep", "andl"), ("enable", "orb"),
                     ("toggle", "xorb"), ("invert", "notl"), ("negate", "negw")):
        assert re.search(rf"\t{op}\s+[^\n]*\(%", body(code, name)), (level, name, body(code, name))
    assert re.search(r"\tmovl\s+\$storage, %eax", body(code, "address")), body(code, "address")
    for name in ("alias", "retained", "prior", "device", "observed"):
        assert not re.search(r"\t(?:testb|addq|subq)\s+[^\n]*\(%", body(code, name)), body(code, name)
    for name, op in (("alias_inc", "incq"), ("alias_dec", "decq"), ("alias_add", "addq"),
                     ("alias_and", "andl"), ("alias_or", "orb"), ("alias_xor", "xorb"),
                     ("alias_neg", "negw"), ("alias_not", "notl"), ("alias_left", "shlq"),
                     ("alias_right", "shrq"), ("alias_signed", "sarl"), ("alias_compare", "cmpw"),
                     ("volatile_output", "addq")):
        assert not re.search(rf"\t{op}\s+[^\n]*\(%", body(code, name)), (level, name, body(code, name))
    assert "lock xaddl" in body(code, "fetch")
    assert re.search(r"\tmovq\s+%rsp, %", body(code, "local_address"))
    assert not re.search(r"\bset\w+\s+%\w+", body(code, "guarded")), body(code, "guarded")
    assert not re.search(r"\bxorl\s+(%\w+), \1\n(?:\.\S+:\n)*\ttestl\s+\1, \1",
                         body(code, "test_path"))
    pointer = body(code, "advance_pointer")
    # DEC preserves carry and reads the incoming flags. SUB replaces
    # them, so the preceding address calculation can set flags too.
    if "decl" in pointer:
        assert re.search(r"leaq\s+\((%\w+),%\w+,1\), \1", pointer), pointer
    else:
        assert re.search(r"addq\s+%\w+, %\w+", pointer), pointer
    if level in ("-Os", "-Oz"):
        for name, op in (("increase", "incq"), ("decrease", "decq"), ("shift", "shlq"),
                         ("down", "shrq"), ("signed_down", "sarl"), ("accumulate", "addq")):
            assert re.search(rf"\t{op}\s+[^\n]*\(%", body(code, name)), (name, body(code, name))
        assert re.search(r"\torl\s+\$-1, %eax", body(code, "minus_one"))
        assert re.search(r"pushq\s+\$42\n\s+popq\s+%rdi", body(code, "one_call"))
        assert "pushq\t$128" not in body(code, "one_call")
        assert "subq" not in body(code, "one_call")
        assert "pushq" not in body(code, "keep_local")
        assert "numbers(,%" in body(code, "lookup"), body(code, "lookup")
        unwind = body(assembly(level, "-funwind-tables"), "two_calls")
        assert re.search(r"pushq\s+\$127\n\.cfi_def_cfa_offset 40\n\s+popq\s+%rsi\n"
                         r"\.cfi_def_cfa_offset 32", unwind), unwind
        assert body(code, "arms").count("$72") == 1, body(code, "arms")
        for text in (code, assembly(level, "-fno-shrink-wrap")):
            arms = body(text, "guarded_arms")
            assert arms.count("$91") == 1 and arms.count("call") == 1, arms
        assert len(re.findall(r"\bset\w+", body(code, "bounded"))) == 1
        assert "xorl" not in body(code, "test_path"), body(code, "test_path")
        live = body(code, "live_condition")
        assert "setl" in live and "testb" not in live, live
        assert "jmp" not in live and len(re.findall(r"\tj\w+", live)) == 1, live
        assert ".p2align 0\n.globl address" in code
for flag in ("-fPIC", "-fPIE", "-mcmodel=large", "-mcmodel=kernel"):
    assert "$storage, %eax" not in body(assembly("-Os", flag), "address")
unfolded = assembly("-Os", "-fno-fold-memory-operands")
assert not re.search(r"\tsubq\s+[^\n]*\(%", body(unfolded, "retreat"))
assert body(assembly("-Os", "-fno-crossjumping"), "arms").count("$72") == 3
