# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the call-interface listing against the emitted definitions and files."""
from pathlib import Path
import re
import subprocess
import sys

cc, arch, output = sys.argv[1:]
flags = {"mips": ["-mprofile=n64"],
         "aarch64": ["-target", "aarch64-none-elf"],
         "x86_64": ["-target", "x86_64-unknown-linux-gnu"]}[arch]
source = Path(__file__).with_suffix(".x")
option = "--print-call-interfaces"

def compile_output(mode, *options):
    result = subprocess.run([cc, mode, *flags, "-O2", *options, source, "-o", output],
                            capture_output=True)
    assert result.returncode == 0, result.stderr.decode()
    assert not result.stdout, result.stdout
    return Path(output).read_bytes(), result.stderr.decode()

def parse(listing):
    rows = {}
    for line in listing.splitlines():
        prefix, symbol, interface, *fields = line.split("\t")
        assert prefix == "call-interface" and symbol not in rows, line
        assert interface in ("private", "fixed"), line
        row = dict(field.split("=", 1) for field in fields)
        assert list(row) == ["reason", "dropped", "constants", "returned", "kept"], line
        assert (row["reason"] == "-") == (interface == "private"), line
        rows[symbol] = row
    return rows

plain, quiet = compile_output("-S")
assert quiet == "", quiet
listed, listing = compile_output("-S", option)
assert listed == plain
rows = parse(listing)
assert list(rows) == re.findall(r"^\.type\s+([^,]+),\s*[@%]function$", plain.decode(), re.M)
assert set(rows) == {"adjust", "entry", "addressed", "specified", "variable", "replaceable", "pair_sum"}

obj, quiet = compile_output("-c")
listed_obj, obj_listing = compile_output("-c", option)
assert not quiet and obj == listed_obj and obj_listing == listing

for name, reason in [("entry", "global"), ("addressed", "address-taken"),
                     ("specified", "explicit-abi"), ("variable", "variadic"), ("replaceable", "weak")]:
    assert rows[name]["reason"] == reason, rows[name]
    assert all(rows[name][key] == "-" for key in ("dropped", "constants", "returned")), rows[name]
assert rows["replaceable"]["kept"] == "-"
adjust = rows["adjust"]
assert adjust["reason"] == "-" and adjust["kept"] != "-", adjust
if arch == "x86_64":
    assert rows["pair_sum"]["reason"] == "target-unsupported", rows["pair_sum"]
    assert [adjust[k] for k in ("dropped", "constants", "returned")] == ["-", "1=-7", "-"], adjust
else:
    assert adjust["dropped"] == "0,1" and adjust["constants"] == "1=-7", adjust
    assert adjust["returned"] == {"mips": "2=a0,3=v0", "aarch64": "2=x2,3=x0"}[arch], adjust
    # A fixed leaf can still have an exact summary. Neither its result nor
    # the register its caller has to fill can keep an unrelated value.
    kept = {reg.split("/")[0] for reg in rows["addressed"]["kept"].split(",")}
    if arch == "mips":
        assert "t7" in kept and kept.isdisjoint({"v0", "a0", "k0", "k1"}), kept
    else:
        assert "x10" in kept and kept.isdisjoint({"x0", "x16", "x17", "x30"}), kept

_, listing = compile_output("-S", option, "-fno-private-abi")
disabled = parse(listing)
assert disabled.keys() == rows.keys()
for row in disabled.values():
    assert row["reason"] == "disabled", row
    assert all(row[key] == "-" for key in ("dropped", "constants", "returned")), row
if arch == "aarch64":
    assert disabled["addressed"]["kept"] != "-"
_, listing = compile_output("-S", option, "-fno-ipa-ra")
assert all(row["kept"] == "-" for row in parse(listing).values())

error = subprocess.run([cc, *flags, "-E", option, source], capture_output=True)
assert error.returncode and b"--print-call-interfaces requires -S or -c" in error.stderr
