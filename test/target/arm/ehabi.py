# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the program decoded by an independent EHABI reader."""
import re
import shutil
import subprocess
import sys
from pathlib import Path

cc, ld, directory = sys.argv[1:]
work = Path(directory)
work.mkdir(exist_ok=True, parents=True)
readelf = shutil.which("readelf")
if not readelf:
    sys.exit(77)

(work / "frames.x").write_text("""
i32 next(i32 a);
global i32 wrap(i32 a) { return next(a) + a; }
global i32 leaf(i32 a) { return a + 1; }
global f32 hold(f32 x) { return (f32)next(5) + x; }
""")
for state in ["-marm", "-mthumb"]:
    compiler = [cc, "-target", "armv7-unknown-linux-gnueabihf", "-mabi=aapcs_vfp", state]
    flags = [*compiler, "-O2", "-funwind-tables", "-funwind-format=ehabi", "-c", "frames.x", "-o", "frames.o"]
    subprocess.run(flags, cwd=work, check=True)
    subprocess.run([ld, "-e", "wrap", "frames.o", "--defsym=next=0x10100",
                    "--defsym=__aeabi_unwind_cpp_pr0=0x10300", "--defsym=__aeabi_unwind_cpp_pr1=0x10400",
                    "-o", "image"], cwd=work, check=True)
    text = subprocess.check_output([readelf, "-u", "image"], text=True, cwd=work)
    assert len(set(re.findall(r"^0x[0-9a-f]+", text, re.M))) == 3, text
    assert "index: 1" in text and "index: 0" in text and "D8" in text, text
    # Each out-of-line personality 1 record ends with an empty
    # descriptor list immediately after the extra instruction words.
    dump = subprocess.check_output([readelf, "-x", ".ARM.extab", "image"], cwd=work, text=True)
    words = [int.from_bytes(bytes.fromhex(word), "little")
             for line in dump.splitlines() if line.strip().startswith("0x")
             for word in line.split()[1:5] if re.fullmatch(r"[0-9a-fA-F]{8}", word)]
    index = 0
    while index < len(words):
        assert words[index] >> 24 == 0x81
        index += 1 + ((words[index] >> 16) & 255)
        assert index < len(words) and words[index] == 0, dump
        index += 1
    assert index == len(words) and index > 0
    # The following function has no recipe. A backtrace must stop here
    # instead of applying hold's VFP saves to its caller.
    (work / "plain.x").write_text("global i32 next(i32 a) { return a; }\n")
    subprocess.run([*compiler, "-c", "plain.x", "-o", "plain.o"], cwd=work, check=True)
    subprocess.run([ld, "-e", "wrap", "frames.o", "plain.o",
                    "--defsym=__aeabi_unwind_cpp_pr0=0x10300", "--defsym=__aeabi_unwind_cpp_pr1=0x10400",
                    "-o", "mixed"], cwd=work, check=True)
    text = subprocess.check_output([readelf, "-u", "mixed"], text=True, cwd=work)
    assert text.count("cantunwind") == 1, text
    result = subprocess.run([*flags, "-fasynchronous-unwind-tables"], cwd=work,
                            text=True, capture_output=True)
    assert result.returncode and "asynchronous" in result.stderr

# A T16 push can reserve two local words below the real saves.
# Unwinding skips them, even when no SUB instruction adjusted SP.
(work / "small.x").write_text("""
u32 next(u32 n);
global u32 frame(u32 x) {
    volatile u32 n = x;
    return next(x) + n;
}
""")
subprocess.run([cc, "-target", "thumbv6m-none-eabi", "-Os", "-funwind-tables", "-funwind-format=ehabi",
                "-c", "small.x", "-o", "small.o"], cwd=work, check=True)
text = subprocess.check_output([readelf, "-u", "small.o"], text=True, cwd=work)
assert re.search(r"vsp = vsp \+ 8\b.*pop \{r7, r14\}", text, re.S), text
