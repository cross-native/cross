# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Build the manual startup and a payload with a data and a code pointer."""
import subprocess
import sys
from pathlib import Path

cc, assembler, ld, directory, emulator = sys.argv[1:]
root = Path(__file__).resolve().parents[3]
out = Path(directory)
out.mkdir(parents=True, exist_ok=True)


def call(*args, fail=False):
    p = subprocess.run(args, cwd=out, capture_output=True, text=True, timeout=45)
    assert bool(p.returncode) == fail, (args, p.returncode, p.stdout, p.stderr)
    return p


def assemble(profile, name, body):
    (out / (name + ".s")).write_text(body)
    call(assembler, "-mprofile=" + profile, name + ".s", "-o", name + ".o")


def build(profile, heading, name="run"):
    doc = (root / "doc/targets.md").read_text().split("### " + heading + "\n")[1]
    assemble(profile, "start", doc.split("```text\n")[1].split("```")[0])
    call(cc, "-O2", "-mprofile=" + profile, "-fcheck-machine-writes", "-c",
         "-DENTRY=" + name, Path(__file__).with_name("main.x"), "-o", "main.o")


def expected():
    n = 0xabcde12345678901 + 23
    return ((n >> 32) ^ n ^ 0x734752ac) & 0xffffffff


def custom(fmt, args):
    script = (root / "model" / (fmt + ".ld")).read_text()
    (out / "custom.ld").write_text(script.replace(f"format({fmt})", f"format({fmt}, {args})"))
