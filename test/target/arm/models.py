# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check ARM model selection independently of code generation."""

import re
import subprocess
import sys
from pathlib import Path

cc, directory = sys.argv[1:]
out = Path(directory)
out.mkdir(exist_ok=True, parents=True)


def query(*args):
    return subprocess.check_output([cc, *args], text=True)


def options(triple, *flags):
    text = query("-target", triple, *flags, "--print-options=target")
    return dict(re.findall(r"^m\.([\w.-]+) .*?value: (\S+)", text, re.MULTILINE))


assert "arm" in query("--print-targets")
profiles = query("--print-profiles")
for name in ("arm-eabi", "armv7-linux"):
    assert name in profiles
for triple, cpu, features in [
    ("arm-none-eabi", "arm7tdmi", ""),
    ("armv5te-none-eabi", "arm946e-s", "v5te"),
    ("armv6k-none-eabi", "arm11mpcore", "v5te v6 v6k vfpv2"),
    ("arm-linux-gnueabihf", "cortex-a9", "v5te v6 v6k v7-a vfpv2 vfpv3-d16 mp sec"),
]:
    opts = options(triple)
    assert opts["arch"] == opts["tune"] == cpu, opts
    assert opts["risc-cisc-balance"] == "50"
    for balance in ("0", "100"):
        assert options(triple, "-mrisc-cisc-balance=" + balance)["risc-cisc-balance"] == balance
    for feature in [
        "v5te",
        "v6",
        "v6k",
        "v7-a",
        "vfpv2",
        "vfpv3-d16",
        "mp",
        "sec",
        "idiv",
        "virt",
    ]:
        assert (opts[feature] == "on") == (feature in features.split()), (cpu, feature)
    abis = query("-target", triple, "--print-abis")
    for name in ("x", "aapcs", "aapcs_vfp"):
        assert f"  {name}  " in abis
    assert abis.strip().endswith(
        "default: " + ("aapcs_vfp" if triple.endswith("hf") else "aapcs")
    ), abis

opts = options("armv7-none-eabi", "-mno-vfpv2", "-midiv", "-mtune=arm946e-s")
assert opts["vfpv2"] == opts["vfpv3-d16"] == "off" and opts["idiv"] == "on"
assert opts["arch"] == "cortex-a9" and opts["tune"] == "arm946e-s"
source = out / "one.x"
source.write_text("global i32 one() { return 1; }\n")
assert "bx r14" in query("-target", "arm-none-eabi", "-S", source, "-o", "-")

broken = out / "banks.xm"
broken.write_text("""
abi "inconsistent" {
    architecture = "arm";
    inherits = "aapcs_vfp";
    bank "single" {
        class = "floating";
        register_bits = 32;
        cursor = "vfp";
        backfill_units = 1;
        arguments = ["s0"];
        results = ["s0"];
    }
}
""")
result = subprocess.run([cc, "-target", "armv7-none-eabi", "--model=" + str(broken), "--print-abis"],
                        capture_output=True, text=True)
assert result.returncode and "argument capacity" in result.stderr, result.stderr

for cpu, feature, divide in [
    ("arm926ej-s", "v5te", "off"),
    ("arm1176jzf-s", "v6k", "off"),
    ("mpcore", "v6k", "off"),
    ("cortex-a5", "v7-a", "off"),
    ("cortex-a7", "v7-a", "on"),
    ("cortex-a8", "v7-a", "off"),
    ("cortex-a15", "v7-a", "on"),
]:
    opts = options("arm-none-eabi", "-march=" + cpu)
    assert opts["arch"] == opts["tune"] == cpu
    assert opts[feature] == "on" and opts["idiv"] == divide
    assert options("arm-none-eabi", "-mtune=" + cpu)["idiv"] == "off"
