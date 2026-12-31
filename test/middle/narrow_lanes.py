# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Shifts of byte lanes by a constant stay in vector registers, also where the target only shifts wider lanes."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
Path("shifts.x").write_text("""
typedef u8 bytes [[vector_size(16)]];
typedef i8 signed_bytes [[vector_size(16)]];
typedef u8 wide_bytes [[vector_size(32)]];
typedef i8 wide_signed [[vector_size(32)]];
global void mean(bytes *p, const bytes *q) { *p = (*p + *q) >> 1; }
global void left(bytes *p) { *p <<= 3; }
global void right(signed_bytes *p) { *p >>= 3; }
global void wide_left(wide_bytes *p) { *p <<= 5; }
global void wide_right(wide_signed *p) { *p >>= 7; }
""")
# Loads and stores of each part, one shift, a mask, and two steps for a sign.
cases = {"x86_64": [("x86_64-unknown-linux-gnu", {"mean": 9, "left": 7, "right": 10, "wide_left": 13, "wide_right": 20}),
                    ("x86_64-unknown-linux-gnu -march=x86-64-v3", {"mean": 9, "left": 7, "right": 10, "wide_left": 8, "wide_right": 11})],
         "aarch64": [("aarch64-unknown-linux-gnu", {"mean": 6, "left": 4, "right": 4, "wide_left": 7, "wide_right": 7})]}
for target, limits in cases[arch]:
    for level in ("-O2", "-Os"):
        text = subprocess.check_output([cc, "-target", *target.split(), level, "-S", "shifts.x", "-o", "-"], text=True)
        for name, limit in limits.items():
            body = re.search(rf"^{name}:\n(.*?)^\.size", text, re.M | re.S)[1]
            steps = re.findall(r"^\t[a-z].*", body, re.M)
            assert level == "-Os" or len(steps) <= limit, (target, name, len(steps), body)
            assert "(%rsp)" not in body and "[sp" not in body, (target, level, name, body)
