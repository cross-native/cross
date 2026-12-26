# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Likelihood follows the path to a statement, or the dispatch to a label."""
from pathlib import Path
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
target = ["-mprofile=vr4300-o32"] if arch == "mips" else ["-target", arch + "-unknown-linux-gnu"]


def compile_source(path, *flags):
    return subprocess.run([cc, *target, "-O2", "-fno-eval-calls", *flags, "-S", path, "-o", "-"],
                          capture_output=True, text=True)


result = compile_source(source, "--print-inlining", "-finline-limit=36", "-finline-growth-outside-loops=8")
assert result.returncode == 0, result.stderr
calls = [line.split("\t") for line in result.stderr.splitlines() if line.startswith("inline-call\t")]
reasons = {row[1]: row[6] for row in calls if row[2] == "record"}
for name in ("explicit_hint", "arm", "other", "repeat", "jump", "choose"):
    assert reasons[name] == "cold", reasons
assert reasons["shared"] == "taken", reasons
assert reasons["indirect_error"] == reasons["ends"] == "cold", reasons
assert reasons["ordinary"] == "taken", reasons
for name in ("leaf", "private_path", "alert"):
    assert re.search(r"[.]text[.]unlikely[.][^\s,]*" + name, result.stdout), name
for name in ("shared_path", "kept_hot", "indirect_error"):
    assert not re.search(r"[.]text[.]unlikely[.][^\s,]*" + name, result.stdout), name

probe = Path("diagnostic.x")
for condition, yes, no in (("x", "likely", "likely"), ("$::expect(x, 0)", "likely", "unlikely")):
    probe.write_text(f"global i32 f(i32 x) {{ if ({condition}) [[{yes}]] return 1; else [[{no}]] return 0; }}")
    r = compile_source(probe)
    assert r.returncode == 0 and r.stderr.count("contradictory likelihood hints") == 1, r.stderr
    assert compile_source(probe, "-Werror").returncode
for bad in ("[[likely]] global void f() {}", "global void f() { [[unlikely(1)]] return; }",
            "global void f() { [[likely]] i32 n = 0; }"):
    probe.write_text(bad)
    assert compile_source(probe).returncode, bad
