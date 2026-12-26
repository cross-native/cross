#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Small data must fold into the access, including a field offset."""
import re
import subprocess
import sys
from pathlib import Path

cc, directory = sys.argv[1:]
work = Path(directory)
work.mkdir(parents=True, exist_ok=True)
source = work / "small.x"
source.write_text("""
struct Pair { u32 a; u32 b; };
global struct Pair pair = {1u32, 2u32};
const f64 scale;
global u32 second() { return pair.b; }
global u32 *address() { return &pair.a; }
global f64 multiply(f64 x) { return x * scale + 2.5; }
""")
# Code that never runs may name an address far outside a small object.
outside = work / "outside.x"
outside.write_text("""
global u32 counter;
global u32 after(u32 n) { if (n < 5u32) return counter; return (&counter)[30000]; }
global u32 before() { return *(&counter - 1); }
global u32 *end() { return &counter + 1; }
""")
flags = [cc, "-mprofile=powerpc-eabi", "-O2", "-fdata-sections", "-fcheck-machine-writes",
         "-mdata-bases=ppc-sda,ppc-sda2"]
text = subprocess.check_output([*flags, "-S", source, "-o", "-"], text=True)
for pattern in [r"lwz %r3,pair\+4@sda21\(%r13\)", r"addi %r3,%r13,pair@sda21",
                r"lfd %f\d+,scale@sda21\(%r2\)", r"lfd %f\d+,\.L.*@sda21\(%r2\)",
                r"\.sdata2", r"\.sdata\.pair"]:
    assert re.search(pattern, text), (pattern, text)
assert "lis " not in text, text
subprocess.run([*flags, "-c", source, "-o", work / "small.o"], check=True)
for profile, cpu in (("gamecube", "gekko"), ("wii", "broadway"), ("wiiu", "espresso")):
    explicit = subprocess.check_output([*flags, "-march=" + cpu, "-S", source, "-o", "-"])
    selected = subprocess.check_output([cc, "-mprofile=" + profile, "-O2", "-fdata-sections", "-S", source, "-o", "-"])
    assert selected == explicit, profile
source.write_text("""
u32 obj;
[[naked, clobber("r4", "r5", "r13")]] global void boot() {
    register u32 base "r13";
    base = obj;
    $::_blr();
}
""")
boot = subprocess.check_output([*flags, "-S", source, "-o", "-"], text=True)
assert "obj@ha" in boot and "@sda21" not in boot, boot
source.write_text('global u32 bad(u32 a "r13") { return a; }')
bad = subprocess.run([*flags, "-S", source, "-o", "-"], capture_output=True, text=True)
assert bad.returncode and "base register of data_base" in bad.stderr, bad
text = subprocess.check_output([*flags, "-S", outside, "-o", "-"], text=True)
assert re.search(r"addi %r3,%r13,counter\+4@sda21", text), text
assert not re.search(r"counter(\+120000|-4)@sda21", text), text
