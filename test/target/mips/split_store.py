# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check the stored value and its home after split-range renaming."""
from pathlib import Path
import re
import subprocess
import sys

cc, source, output = sys.argv[1:]
source = Path(source)
partial = source.with_suffix(".prof")
direct = source.with_name("split_store_direct.prof")


def homes(dump, name):
    function = dump.split(f"function {name}\n", 1)[1].split("# Machine IR", 1)[0]
    sections = re.split(r"^(bb\d+) ", function, flags=re.M)
    blocks = dict(zip(sections[1::2], sections[2::2]))
    slots = dict((owner, slot) for slot, owner in
                 re.findall(r"^  (slot\d+) spill [^\n]*?spill-for %(\d+) ", sections[0], re.M))

    def placement(pattern):
        (definition, owner), = [(block, match[1]) for block, code in blocks.items()
                                 for match in re.finditer(pattern, code, re.M)]
        slot = slots[owner]
        stores = [block for block, code in blocks.items()
                  for _ in re.finditer(r"mips\.store " + slot + ":i32,", code)]
        assert any(re.search(r"mips\.load\.\w+ " + slot + ":i32 ", code)
                   for code in blocks.values()), (owner, "missing split reload")
        return definition, stores

    return blocks, placement


for profile, defer in ((None, False), (None, True), (partial, True), (direct, True)):
    flags = ["-fprofile-sample-use=" + str(profile)] if profile else []
    if not defer:
        flags.append("-fno-machine-dce")
    run = subprocess.run([cc, "-S", "-O2", "-mprofile=vr4300-o32", "-fno-eval-calls",
                          "-fno-rematerialize", "--print-machine-after=materialize-call-splits",
                          *flags, source, "-o", output], check=True, text=True, stderr=subprocess.PIPE)
    if profile:
        blocks, placement = homes(run.stderr, "single")
        definition, stores = placement(r"^  %(\d+):i32\([^\n]+? = mips\.mflo ")
        if profile == direct:
            assert stores == [definition], (definition, stores)
            continue
        assert len(stores) == 1 and stores[0] != definition, (definition, stores)
        assert "call @step" in blocks[stores[0]], stores

    blocks, placement = homes(run.stderr, "scan")
    for pattern in (r"^  %(\d+):i32\([^\n]+? = mips\.constant 1947340538:u32",
                    r"^  %(\d+):i32\([^\n]+? = mips\.mflo "):
        definition, stores = placement(pattern)
        if profile:
            assert stores == [definition], (definition, stores)
        elif defer:
            # Without samples the first call block still saves the value.
            # All other calls now reuse that reaching store.
            assert len(stores) == 1 and stores[0] != definition, (definition, stores)
            assert "call @step" in blocks[stores[0]], stores
        else:
            assert len(stores) > 1 and definition not in stores, (definition, stores)

    # The indexed volatile read feeds newest. The following XOR changes
    # on each pass and only crosses the call on one arm of the branch.
    definition, stores = placement(r"mips\.pointer\.load\.unsigned [^\n]+load side-effects\n"
                                   r"  %(\d+):i32\([^\n]+? = mips\.xor ")
    assert len(stores) == 1 and stores[0] != definition, (definition, stores)
    assert "call @step" in blocks[stores[0]], stores
