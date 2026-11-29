# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compile each serializer module and link the three groups into one program."""
from pathlib import Path
import subprocess
import sys

cc, mode, consumer, cxx, source, directory = sys.argv[1:]
if mode != "llvm":
    version = subprocess.check_output([consumer, "-dumpfullversion", "-dumpversion"], text=True)
    if int(version.split(".")[0]) < 14:
        sys.exit(77)
work = Path(directory)
work.mkdir(parents=True, exist_ok=True)
source = Path(source)
inputs = [f"app={source}/app.x", f"lib={source}/util.x", f"lib={source}/lib.x",
          str(source / "plain.x"), f"app={source}/util.x"]
emit = {"llvm": "-emit-llvm", "gimple": "-emit-gimple", "rtl": "-emit-gimple=rtl"}[mode]
suffix = ".ll" if mode == "llvm" else ".gimple.c"
cmd = [cc, emit, "-O2", "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi"]

def run(*args):
    subprocess.run(args, cwd=work, check=True, stdout=subprocess.PIPE)

paths = ["app" + suffix, "lib-module" + suffix, "plain-module" + suffix]
run(*cmd, *inputs, "-o", f"lib={paths[1]}", "-o", paths[2], "-MD", "-MF", "modules.d")
targets = (work / "modules.d").read_text().split(": ", 1)[0].split()
assert sorted(targets) == sorted(paths), targets
for i, path in enumerate(paths):
    flags = ["-x", "ir"] if mode == "llvm" else ["-fgimple", "-x", "c"]
    run(consumer, *flags, "-c", path, "-o", f"module{i}.o")
run(cxx, source / "runner.cpp", "module0.o", "module1.o", "module2.o", "-o", "run")
run(work / "run")

# Single named groups accept ordinary -o, including on non-ELF targets.
single = subprocess.check_output([cc, emit, "-target", "x86_64-apple-darwin",
                                  f"one={source}/plain.x", "-o", "-"], cwd=work)
assert b"plain_value" in single and b".cross.groups" not in single
# Check diagnostics before replacing any of the modules.
before = (work / paths[0]).read_bytes()
bad = subprocess.run([*cmd, *inputs, "-o", f"lib=./{paths[0]}"], cwd=work, capture_output=True)
assert bad.returncode and b"multiple outputs" in bad.stderr
assert (work / paths[0]).read_bytes() == before
