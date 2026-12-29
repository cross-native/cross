# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A software floating operation is as long as a function. Copies of it count."""

from pathlib import Path
import subprocess
import sys

cc, path = sys.argv[1:3]
soft, hard = (flags.split() for flags in sys.argv[3:])
source = Path(path)
calls = "\n".join(f"    a = add(a, b);  a = scale(a, {n}.5f32);" for n in range(1, 21))
source.write_text(f"""
struct V {{ f32 x, y, z, w; }};
static inline struct V add(struct V a, struct V b) {{
    return (struct V){{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}};
}}
static inline struct V scale(struct V a, f32 s) {{
    return (struct V){{a.x * s, a.y * s, a.z * s, a.w * s}};
}}
global struct V walk(struct V a, struct V b) {{
{calls}
    return a;
}}
""")


def build(*flags):
    result = subprocess.run(
        [cc, *flags, "-fno-eval-calls", "-fcheck-machine-writes", "--print-inlining", "-c", source,
         "-o", source.with_suffix(".o")], check=True, capture_output=True, text=True)
    rows = [line.split("\t") for line in result.stderr.splitlines()]
    return (sum(row[0] == "inline-call" and row[6] == "taken" for row in rows),
            sum(int(row[3]) for row in rows if row[0] == "inline-function"))


taken, size = build(*hard, "-Os")
assert taken == 40, taken
taken, size = build(*soft, "-Os")
assert taken == 0 and size < 8000, (taken, size)
# Compare the inliner's growth budget under the same expansion policy.
# A size build can share arithmetic which a speed build keeps in place.
taken, expanded = build(*soft, "-Os", "-fno-share-operations")
assert taken == 0 and size <= expanded, (taken, size, expanded)
taken, fast = build(*soft, "-O2", "-fno-share-operations")
assert taken < 40 and fast < 2 * expanded, (taken, fast, expanded)
# With a speed budget the calls replace the record transfers.
taken, total = build(*soft, "-O2")
assert taken == 40, (taken, total)
# Without a group budget every copy must still have a payer.
for flags in (("-O1",), ("-O2", "-finline-unit-growth=0")):
    taken, total = build(*soft, *flags)
    assert taken == 0, (flags, taken, total)
