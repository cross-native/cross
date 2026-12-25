# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Verify both widening-load tests and the price of speculated predicates."""
from pathlib import Path
import re
import subprocess
import sys

cc, cxx, output, abi = sys.argv[1:]
source = Path(__file__).with_name("guarded_values.x")
runner = source.parents[2] / "support/native_entry.cpp"
directory = Path(output)
directory.mkdir(parents=True, exist_ok=True)
args = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=" + abi,
        "-fno-eval-calls", "-fcheck-machine-writes"]


def dump(stage, flags):
    result = subprocess.run(
        [*args, "-S", *flags, "--print-machine-after=" + stage, source, "-o", "-"],
        text=True, capture_output=True, check=True,
    )
    return result.stderr


def function(dump, name):
    return dump.split("\nfunction " + name + "\n", 1)[1].split("\nfunction ", 1)[0]


for flags, enable in (
    (["-O2"], True), (["-O3"], True),
    (["-O3", "-fno-machine-combine"], False),
    (["-Os"], False), (["-Oz"], False),
):
    listing = dump("fold-narrow-loads", [*flags, "-fno-if-conversion"])
    for name, mask in (("byte_guard", 128), ("word_guard", 49152)):
        body = function(listing, name)
        assert ("x86.zext.load" in body) == enable, (abi, flags, name)
        test = re.search(rf"\b{mask}:u(?:32|64) predicate x86.test.eq.imm\b", body)
        assert bool(test) == enable, (abi, flags, name)
    assert "x86.zext.load" not in function(listing, "raw_byte"), (abi, flags)
    # A select uses the flags of the test as well.
    asm = subprocess.check_output([*args, "-S", *flags, source, "-o", "-"], text=True)
    for name in ("byte_guard", "word_guard"):
        assert "sete" not in asm.split("\n" + name + ":\n", 1)[1].split("\n.size ", 1)[0], (abi, flags, name)


def range_guard(listing):
    body = function(listing, "validate_packet")
    return next(block for block in re.split(r"(?m)^bb[0-9]+ ", body)
                if re.search(r"\b64:u[0-9]+ predicate x86.cmp.uge.imm\b", block))


# The branch on the combined byte range leaves the comparison against
# the final position on its own path.
for flags in (["-O3"], ["-O3", "-fno-schedule-insns2"]):
    listing = dump("schedule-across-blocks", flags)
    assert "x86.cmp.ne" not in range_guard(listing), (abi, flags)
    assert "x86.cmp.ne" in function(listing, "validate_packet"), (abi, flags)

for flags in (
    ["-O2"], ["-O3"], ["-O3", "-fno-schedule-insns2"],
    ["-O3", "-fno-machine-combine"], ["-Os"], ["-Oz"],
):
    obj = directory / "probe.o"
    exe = directory / "probe"
    subprocess.run([*args, *flags, "-c", source, "-o", obj], check=True)
    subprocess.run([cxx, "-no-pie", "-DCROSS_ENTRY=test_entry", runner, obj, "-o", exe], check=True)
    subprocess.run([exe], check=True)
