# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""ld names the targets of indirect calls that the counts tell, and cc reads them."""
import csv
from pathlib import Path
import re
import subprocess
import sys

cc, ld, source, output = map(lambda name: Path(name).resolve(), sys.argv[1:])
output.mkdir(parents=True, exist_ok=True)


def run(*args):
    command = tuple(map(str, args))
    result = subprocess.run(command, cwd=output, text=True, capture_output=True)
    assert result.returncode == 0, (command, result.stderr, result.stdout)
    return result.stdout


FLAGS = ("-mprofile=vr4300-o32", "-O2", "-ffunction-sections", "-fno-eval-calls",
         "-fprofile-sample-module=fixture")
run(cc, *FLAGS, "-fprofile-sample-capture", "-c", source, "-o", "capture.o")
run(ld, "-m", "elf32btsmip", "-e", "test_entry", "capture.o", "-o", "capture.elf")
lines = run(ld, "--dump-sample-probes", "capture.elf").splitlines()
rows = list(csv.DictReader(lines[1:], delimiter="\t"))
start = {row["root"]: int(row["pc"], 16) for row in rows if row["kind"] == "root"}
total = [row for row in rows if row["root"] == "total" and not row["path"]]
call, = {(row["probe"], int(row["pc"], 16)) for row in total if row["kind"] == "call"}
counts = {int(row["pc"], 16): 100000 for row in total if row["kind"] in ("root", "block", "call")}
text = "".join(f"{pc:x} {count}\n" for pc, count in sorted(counts.items()))
targets = f"{call[1]:x}->{start['thrice']:x} 90000\n0x{call[1]:x}->0x{start['quarter']:x} 10000\n"
(output / "counts.txt").write_text(text + targets)
(output / "plain.txt").write_text(text)


def profile(*files):
    return run(ld, "--print-sample-profile", "capture.elf", *(f"--sample-counts={file}" for file in files))


assert f" {call[0]}: 100000 quarter:10000 thrice:90000\n" in profile("counts.txt"), profile("counts.txt")
assert f" {call[0]}: 200000 quarter:20000 thrice:180000\n" in profile("counts.txt", "counts.txt")
assert f" {call[0]}: 100000\n" in profile("plain.txt")


def body(file):
    (output / "use.prof").write_text(profile(file))
    assembly = run(cc, *FLAGS, "-fprofile-sample-use=use.prof", "-S", source, "-o", "-")
    return assembly.split("\ntotal:\n", 1)[1].split("\n.end total\n", 1)[0]


# The usual target runs without a call behind a test for its address.
promoted, plain = body("counts.txt"), body("plain.txt")
assert "%lo(thrice)" in promoted and len(re.findall(r"\tjalr\t", promoted)) == 1, promoted
assert "thrice" not in plain and len(re.findall(r"\tjalr\t", plain)) == 1, plain
for malformed in ("80000000-> 3", "80000000->x 3", "80000000->80000010"):
    (output / "bad.txt").write_text(malformed + "\n")
    result = subprocess.run((str(ld), "--print-sample-profile", "capture.elf", "--sample-counts=bad.txt"),
                            cwd=output, text=True, capture_output=True)
    assert result.returncode and "line 1: expected an address and a count" in result.stderr, (malformed, result)
