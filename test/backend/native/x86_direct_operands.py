# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Locals in memory, globals, constants, and unchanged arguments need no extra register moves."""
import pathlib
import re
import subprocess
import sys

cc, host_cxx, runner = sys.argv[1:]
source = pathlib.Path(__file__).with_suffix(".x")


def functions(*flags):
    command = [cc, "-target", "x86_64-unknown-linux-gnu", "-fno-eval-calls", *flags, source]
    text = subprocess.check_output([*command, "-S", "-o", "-"], text=True)
    obj = "direct.o"
    subprocess.check_call([*command, "-c", "-o", obj])
    subprocess.check_call([host_cxx, "-no-pie", "-DCROSS_ENTRY=test_entry", runner, obj, "-o", "direct"])
    subprocess.check_call(["./direct"])
    return dict(re.findall(r"^(\w+):\n(.*?)^\.size", text, re.M | re.S))


COPY = r"\tmov(?:[bwlq]|aps)\t(%\w+), (%\w+)\n"
STAGED_STORE = COPY + r"\tmov(?:[bwlq]|s[sd])\t\2, -?\d+\(%rsp\)"
STAGED_LOAD = r"\tmov(?:[bwlq]|zbl|zwl|s[sd])\t-?\d+\(%rsp\), (%\w+)\n\tmov(?:[bwlq]|aps)\t\1, %"

for level in ("O1", "O2", "O3", "Os", "Oz"):
    bodies = functions("-" + level)
    for name in ("words", "widths", "floats", "constants"):
        assert not re.search(STAGED_STORE, bodies[name]), (level, name, bodies[name])
        assert not re.search(STAGED_LOAD, bodies[name]), (level, name, bodies[name])
    # The constants go to memory directly, except the one of 37 bits.
    for form in (r"movb\t\$7", r"movw\t\$300", r"movl\t\$4294967291", r"movq\t\$-9"):
        assert re.search(r"\t" + form + r", \d*\(%rsp\)", bodies["constants"]), (level, form, bodies["constants"])
    assert "movabsq\t$78187493530" in bodies["constants"], bodies["constants"]
    assert re.search(r"\tmovl\t\$11, \w+\(%rip\)", bodies["store"]), (level, bodies["store"])
    assert re.search(r"\tmovq\t\$-3, \w+\(%rip\)", bodies["store"]), (level, bodies["store"])
    # Only the pointer outlives the first call. A push/pop of an
    # immediate transfers a constant without saving a register.
    answers = bodies["answers"]
    short = level in ("Os", "Oz")
    one = r"\tpushq\t\$1\n\tpopq\t%rax\n" if short else r"\tmovl\t\$1, %eax\n"
    assert re.search(one, answers), (level, answers)
    if short:
        answers = re.sub(r"\tpushq\t\$-?\d+\n\tpopq\t%\w+\n", "", answers)
    assert answers.count("\tpushq\t") <= 1, (level, answers)


def argument_copies(body):
    return len(re.findall(r"\t(?:movq\t%\w+, |pushq\t%\w+\n\tpopq\t)%rdi\n", body))


# For size, RDI carries the first argument. One copy serves the three calls
# up to other(), which changes the register, and another the last one.
found = {flags: argument_copies(functions("-Os", *flags)["repeated"])
         for flags in ((), ("-fno-ipa-ra",), ("-fno-cprop-registers",))}
assert found[()] == 2 < min(found["-fno-ipa-ra",], found["-fno-cprop-registers",]), found
# Where the function's own ABI preserves RDI, private calls leave it alone,
# as they do when the program reserves it.
for flags in (("-mabi=ms_abi",), ("-ffixed-rdi",)):
    assert "%rdi" not in functions("-Os", *flags)["repeated"], flags
