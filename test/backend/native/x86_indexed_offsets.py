# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A constant offset of the base joins an indexed access's displacement, and the program still runs."""
import pathlib
import re
import subprocess
import sys

cc, host_cxx, runner = sys.argv[1:]
source = pathlib.Path(__file__).with_suffix(".x")
FOLDED = {"load_word": 4, "load_real": 72, "load_byte": 136, "store_word": 4, "store_real": 72, "load_far": 400,
          "load_before": -28}

for level in ("O1", "O2", "Os", "Oz"):
    command = [cc, "-target", "x86_64-unknown-linux-gnu", "-" + level, source]
    text = subprocess.check_output([*command, "-S", "-o", "-"], text=True)
    bodies = dict(re.findall(r"^(\w+):\n(.*?)^\.size", text, re.M | re.S))
    for name, offset in FOLDED.items():
        accesses = re.findall(r"(-?\d*)\(%\w+,%\w+(?:,\d)?\)", bodies[name])
        assert accesses == [str(offset)], (level, name, bodies[name])
        assert not re.search(r"\t(add|lea)", bodies[name]), (level, name, bodies[name])
    assert re.findall(r"(-?\d*)\(%\w+,%\w+,4\)", bodies["load_two"]) == ["4", "8"], (level, bodies["load_two"])
    for name, offset in (("many_far", 400), ("beyond", 0x7ffffff0), ("address_kept", 4)):
        assert re.search(rf"\t(addq\t\${offset}, |leaq\t{offset}\(%)", bodies[name]), (level, name, bodies[name])
    obj = f"offsets-{level}.o"
    subprocess.check_call([*command, "-c", "-o", obj])
    subprocess.check_call([host_cxx, "-no-pie", "-DCROSS_ENTRY=test_entry", runner, obj, "-o", "offsets"])
    subprocess.check_call(["./offsets"])
