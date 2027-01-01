# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run floating-point code on ARM and check its copies, constants, conditions and order."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

cc, assembler, ld, directory = sys.argv[1:]
startup = Path(__file__).resolve().parents[2] / "backend/native/linux_start.x"
work = Path(directory)
work.mkdir(exist_ok=True, parents=True)
source = Path(__file__).with_suffix(".x")
qemu = shutil.which("qemu-arm") or shutil.which("qemu-arm-static")
if not qemu:
    sys.exit(77)


def text(options, level="-O2"):
    out = subprocess.check_output([cc, *options, level, "-fcheck-machine-writes", "-S", source, "-o", "-"], text=True)
    names = re.findall(r"(?m)^(\w+):$", out)
    return {name: out.split("\n" + name + ":\n")[1].split("\n.size")[0] for name in names}


def expect(body, *patterns):
    for pattern in patterns:
        assert re.search(pattern, body), pattern + "\n" + body


def reject(body, *patterns):
    for pattern in patterns:
        assert not re.search(pattern, body), pattern + "\n" + body


for target, cpu, options in (
        ("armv6k", "arm11mpcore", ("-mabi=aapcs",)),
        ("armv7", "cortex-a9", ("-mabi=aapcs_vfp",)),
        ("armv7", "cortex-a9", ("-mabi=aapcs_vfp", "-mthumb")),
        ("armv7", "cortex-a9", ("-mabi=aapcs", "-mtune=cortex-a53"))):
    flags = ("-target", target + "-none-eabi", *options)
    subprocess.run([cc, "-target", target + "-none-eabi", "-O2", "-c", startup, "-o", work / "start.o"], check=True)
    for level in ("-O0", "-O1", "-O2", "-O3", "-Os", "-Oz"):
        program = work / "program"
        subprocess.run([cc, *flags, level, "-fcheck-machine-writes", "-c", source, "-o", program.with_suffix(".o")], check=True)
        subprocess.run([ld, work / "start.o", program.with_suffix(".o"), "-o", program], check=True)
        result = subprocess.run([qemu, "-cpu", cpu, program], timeout=60)
        assert result.returncode == 0, (flags, level, result.returncode)

hard = ("-target", "armv7-none-eabi", "-mabi=aapcs_vfp")
for state in ((), ("-mthumb",)):
    code = text((*hard, *state))
    expect(code["signed_value"], r"vcvt\.s32\.f64")
    # A double moves whole, if at all. Reading it after its halves were
    # written apart stalls some cores.
    for name in ("joined", "exchanged"):
        reject(code[name], r"vmov\.f32 s\d*[02468],s\d*[02468]\n\s*vmov\.f32 s\d*[13579],s\d*[13579]\n")
    reject(code["joined"], r"vmov\.f64")
    around = text((*hard, *state, "-fno-ipa-ra"))
    expect(around["kept"], r"vstmdb r13!,\{d8", r"vldmia r13!,\{d8")
    expect(around["kept_single"], r"vstmdb r13!,\{d8\}", r"vcmp\.f64 d\d+,#0")
    # Rounding takes no branch that random signs mispredict.
    expect(code["rounded"], r"vsubmi\.f32", r"vaddpl\.f32", r"vcmp\.f32 s\d+,#0", r"vmov\.f32 s\d+,#0\.5")
    expect(code["positive"], r"vcmp\.f64 d0,#0", r"movgt r0,#5")
    expect(code["constants"], r"vmov\.f32 s\d+,#2\.5", r"vldr s\d+,\.L")
    reject(code["constants"], r"\tvmov s\d+,r")
    # The three sums of a pixel advance together.
    expect(code["mixed"], r"vmul\.f32[^v]+(?:v(?:mla|cvt)[^\n]+\n[^v]*)*vmul\.f32[^\n]+\n(?:[^v]*v(?:mla|mls|cvt)[^\n]+\n)*[^v]*vmul\.f32")
    reject(code["mixed"].split("vmul.f32")[1], "vstr")
    # Fields far from their base share its sum with an immediate.
    assert len(re.findall(r"\tadd r\d+,r0,#16384", code["far_words"])) == 1, code["far_words"]
    reject(code["far_words"], "movw")
    # Another saved register pads the frame.
    reject(around["padded"], r"\t(?:sub|add) r13")
apart = text((*hard, "-fno-if-conversion"))
reject(apart["rounded"], "vsubmi", "vaddpl")
# A single-precision unit moves a double by halves.
single = text(("-target", "thumbv7em-none-eabihf"))
expect(single["exchanged"], r"vmov\.f32")
reject("".join(single.values()), r"vmov\.f64 d\d+,d")
