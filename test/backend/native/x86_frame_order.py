# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""The frame's most used storage has one-byte displacements, and the program still runs."""
import pathlib
import re
import subprocess
import sys

cc, host_cxx, runner = sys.argv[1:]
source = pathlib.Path(__file__).with_suffix(".x")

for level in ("O1", "O2", "Os", "Oz"):
    command = [cc, "-target", "x86_64-unknown-linux-gnu", "-fno-eval-calls", "-" + level, source]
    text = subprocess.check_output([*command, "-S", "-o", "-"], text=True)
    bodies = dict(re.findall(r"^(\w+):\n(.*?)^\.size", text, re.M | re.S))
    for name in ("locals", "spills"):
        frame = int(re.search(r"\tsubq\t\$(\d+), %rsp", bodies[name])[1])
        near = [int(offset or 0) < 128 for offset in re.findall(r"(\d*)\(%rsp\)", bodies[name])]
        assert frame > 600 and near and all(near), (level, name, bodies[name])
    if level in ("Os", "Oz"):
        pages = bodies["pages"]
        assert pages.count("subq\t$4096, %rsp") == 2, pages
        assert pages.count("testb\t$0, (%rsp)") == 3, pages
        cfi = subprocess.check_output([*command, "-fno-ipa-ra", "-funwind-tables", "-S", "-o", "-"], text=True)
        frame = cfi.split("\npages:\n", 1)[1].split("\n.size", 1)[0]
        assert "pushq" in frame and "popq" in frame, frame
        assert len(re.findall(r"subq\s+\$4096, %rsp\n\.cfi_def_cfa_offset [0-9]+\n\s+testb", frame)) == 2, frame
    obj = f"order-{level}.o"
    subprocess.check_call([*command, "-c", "-o", obj])
    subprocess.check_call([host_cxx, "-no-pie", "-DCROSS_ENTRY=test_entry", runner, obj, "-o", "order"])
    subprocess.check_call(["./order"])
