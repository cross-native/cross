# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Small record choices should need no frame."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
flags, stack = {
    "x86_64": (["-target", "x86_64-unknown-linux-gnu"], r"%rsp|\bpushq\b"),
    "aarch64": (["-target", "aarch64-none-elf"], r"\bsp\b"),
    "mips": (["-mprofile=vr4300-o32"], r"^\t[a-z].*\$sp"),
    "powerpc": (["-target", "powerpc-unknown-linux-gnu"], r"%r1\b"),
}[arch]
text = subprocess.check_output([cc, *flags, "-O2", "-S", source, "-o", "-"], text=True)
# PowerPC transfers float bits between the two banks through memory.
for name in (["combine"] if arch == "powerpc" else ["combine", "moment", "sum_point"]):
    body = re.search(rf"^{name}:\n(.*?)^\.(?:end|size) {name}\b", text, re.M | re.S)[1]
    assert not re.search(stack, body, re.M), (name, body)

if arch in ("x86_64", "aarch64"):
    reload = r"\tld\w+ " if arch == "aarch64" else r"\tmov\w+\s+[^,]*\([^)]*\),"
    def reads(name):
        body = re.search(rf"^{name}:\n(.*?)^\.size {name}\b", text, re.M | re.S)[1]
        return re.findall(reload, body)

    assert not reads("copy_updated"), "reloaded a pair of fresh stores"
    assert len(reads("copy_partial")) == 1, "read more than the unchanged half"
    assert len(reads("copy_later")) == 1, "split a distant copy"
    if arch == "aarch64":
        partial = re.search(r"^copy_partial:\n(.*?)^\.size copy_partial\b", text, re.M | re.S)[1]
        assert re.search(r"\tldr x\d+, \[[^]]+, #8\]", partial), "read across a recent store"

if arch == "aarch64":
    update = re.search(r"^update_words:\n(.*?)^\.size update_words\b", text, re.M | re.S)[1]
    assert not re.search(stack, update, re.M), "dispatch spilled a two-word copy"
    # A wide load waits for two narrow stores to drain. Two words travel
    # as a pair, four float lanes as one vector.
    for level in ("-O2", "-O3", "-Os"):
        text = subprocess.check_output([cc, *flags, level, "-S", source, "-o", "-"], text=True)
        for name, copy in (("copy_words", r"\tldp x\d+, x\d+.*\n(?:.*\n)*?\tstp x\d+, x\d+"),
                           ("copy_lanes", r"\tldr q\d+.*\n(?:.*\n)*?\tstr q\d+")):
            body = re.search(rf"^{name}:\n(.*?)^\.size {name}\b", text, re.M | re.S)[1]
            assert re.search(copy, body), (level, name, body)

if arch == "x86_64":
    sysv = subprocess.check_output([cc, *flags, "-mabi=sysv_abi", "-O2", "-S", source, "-o", "-"], text=True)
    relay = re.search(r"^relay:\n(.*?)^\.size relay\b", sysv, re.M | re.S)[1]
    assert not re.search(r"\b(movb|movzbl|shlq|shrq)\b", relay), "record relay splits result registers"
