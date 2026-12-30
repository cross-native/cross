# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Carry inputs can be added first or last. A full word can wrap twice."""
import os
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
targets = {
    "x86_64": (["-target", "x86_64-linux-gnu", "-mabi=sysv_abi"], 64, "adcq", "sbbq"),
    "aarch64": (["-target", "aarch64-linux-gnu", "-mabi=aapcs64"], 64, "adcs", "sbcs"),
    "arm": (["-target", "armv7-linux-gnueabihf", "-mabi=aapcs_vfp"], 32, "adcs", "sbcs"),
    "powerpc": (["-target", "powerpc-linux-gnu", "-mabi=sysv_ppc"], 32, "adde", "subfe"),
}
flags, bits, adc, sbc = targets[arch]
asm = subprocess.check_output([cc, *flags, "-O2", "-fno-eval-calls", "-fcheck-machine-writes",
                               "-S", source, "-o", "-"], text=True)
code = dict(re.findall(r"^([a-z]\w*):\n(.*?)^(?:\.end|\.size)", asm, re.M | re.S))
for name in ("first", "last"):
    assert re.search(rf"\b{adc}\b", code[f"{name}{bits}"]), (arch, name)
assert re.search(rf"\b{sbc}\b", code[f"borrow{bits}"]), arch
assert not re.search(rf"\b{adc}\b", code[f"any{bits}"]), arch
if arch == "aarch64":
    subprocess.run([cc, *flags, "-O2", "-fno-eval-calls", "-c", source, "-o", os.devnull], check=True)
    assert re.search(r"\badcs\b", code["two_words"]), arch
    assert re.search(r"\bsbcs\b", code["difference"]), arch
    assert re.search(r"\bcinc\b", code["plus_word"]), arch
if arch == "x86_64":
    assert re.search(r"\badcq\s+\$0,", code["plus_word"]), arch
    assert re.search(r"\bsbbq\s+\$0,", code["minus_word"]), arch
    for name, op in (("accumulate", "addq"), ("deduct", "subq")):
        assert re.search(rf"\b{op}\s+%\w+,\s*\(", code[name]), name
    for name in ("debt", "upper_debt"):
        assert len(re.findall(r"\badcq\b", code[name])) == 2, name
        assert not re.search(r"\bnegq\b", code[name]), name
if arch == "arm":
    # Thumb-1 requires a two-address ADCS. Exercise the assembler too.
    subprocess.run([cc, "-target", "thumbv6m-none-eabi", "-mabi=aapcs", "-O2",
                    "-fno-eval-calls", "-c", source, "-o", os.devnull], check=True)
