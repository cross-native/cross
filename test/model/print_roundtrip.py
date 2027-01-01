# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Print each shipped declaration once and reload all as one replacement file."""
from pathlib import Path
import re
import subprocess
import sys

cc, root, directory = sys.argv[1:]
root, out = Path(root), Path(directory)
out.mkdir(exist_ok=True, parents=True)
triples = dict(mips="mips-unknown-elf", x86_64="x86_64-unknown-linux-gnu", aarch64="aarch64-none-elf",
               powerpc="powerpc-none-eabi", arm="arm-none-eabi", riscv="riscv64-unknown-elf")


def run(*args):
    result = subprocess.run([cc, *args], capture_output=True)
    assert not result.returncode, result.stderr.decode()
    return result.stdout


seen = set()
texts = []
for path in sorted((root / "model").glob("*.xm")):
    queries = []
    arch = next((arch for arch in triples if path.name.startswith(arch)), "x86_64")
    for kind, name in re.findall(r'^([a-z_]+) "([^"]+)" \{', path.read_text(), re.M):
        key = (arch if kind in ("abi", "cpu", "instruction") else "", kind, name)
        assert key not in seen, key
        seen.add(key)
        queries.append(f"--print-model-entry={kind}:{name}")
    text = run("-target", triples[arch], *queries)
    assert text.count(b"    replaces = true;\n") == len(queries)
    assert b"    inherits =" not in text
    texts.append(text)
replacement = out / "shipped.xm"
replacement.write_bytes(b"".join(texts))
overlay = f"--model={replacement}"
assert run("--print-profiles") == run(overlay, "--print-profiles")
for triple in [*triples.values(), "mips64-unknown-elf"]:
    flags = ["-target", triple]
    for query in ["--print-abis", "--print-cpus"]:
        assert run(*flags, query) == run(*flags, overlay, query), (triple, query)
    if triple in (triples["arm"], triples["riscv"]):
        continue  # Model and assembly tools only.
    for unit in ["address_offsets", "bitwise_conditions", "branch_combining"]:
        source = root / "test/middle" / (unit + ".x")
        if triple == triples["powerpc"] and unit == "bitwise_conditions":
            # The common bitwise sample includes i128 parameters.
            source = root / "test/target/powerpc/codegen/integers.x"
        for level in ["-O0", "-O2"]:
            args = [*flags, level, source]
            assert run(*args, "-S", "-o", "-") == run(overlay, *args, "-S", "-o", "-"), (triple, unit, level)
            obj = out / "sample.o"
            run(*args, "-c", "-o", obj)
            expected = obj.read_bytes()
            run(overlay, *args, "-c", "-o", obj)
            assert obj.read_bytes() == expected, (triple, unit, level)
print(f"{len(seen)} shipped entries round-tripped")
