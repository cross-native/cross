# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""profile_files.py CC TARGET WORK: a sample profile counts lines from the declaration of their function, so the lines of
a file that the function's body includes have no count there, and moving the function within its file changes nothing."""
import re
import subprocess
import sys
from pathlib import Path

cc, target, work = sys.argv[1], sys.argv[2], Path(sys.argv[3])
work.mkdir(parents=True, exist_ok=True)
(work / "part.h").write_text("// The next lines are as far from the top as\n" * 6 + """    if (x & 1) x = visit(x);
    else x = visit(x ^ 5);
""")
source = """u32 visit(u32 x);

global u32 work(u32 x) {
    x += 1;
#include "part.h"
    if (x > 9)
        x = visit(x + 3);
    return x;
}
"""
# Counts of the lines after the declaration of `work`: its own call never ran.
(work / "work.prof").write_text("work:3000:1000\n 1: 1000\n 3: 1000\n 4: 0\n 5: 1000\n")


def body(lines):
    path = work / "work.x"
    path.write_text("\n" * lines + source)
    result = subprocess.run([cc, "-target", target, "-O2", "-S", f"-fprofile-sample-use={work / 'work.prof'}", path,
                             "-o", "-"], check=True, capture_output=True, text=True).stdout
    return re.sub(r"\.L[\w.$]+", ".L", result)


expected = body(0)
assert "work.cold" in expected, expected
for lines in (1, 4, 100):
    assert body(lines) == expected, f"{lines} blank lines before the function change its code"
