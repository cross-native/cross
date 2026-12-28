# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Execute scalar and vector selects, including unordered comparisons."""
from pathlib import Path
import re
import subprocess
import sys

cc, cxx, path = sys.argv[1:]
out = Path(path)
out.mkdir(parents=True, exist_ok=True)
source = Path(__file__).with_suffix(".x")
model = source.parents[2] / "middle/floating_environment/environments.xm"
args = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-fcheck-machine-writes"]


def body(text, name):
    return text.split(f"\n{name}:\n", 1)[1].split(f"\n.size {name},", 1)[0]


for mode, flags in (("speed", ["-O2"]), ("sse", ["-O3"]), ("avx", ["-O3", "-mavx2"]), ("size", ["-Os"]),
                    ("strict", ["-O3", f"--model={model}", "-mprofile=trapping-fp",
                                "-ffp-exception-behavior=strict"])):
    code = subprocess.check_output([*args, *flags, "-S", source, "-o", "-"], text=True)
    obj = out / (mode + ".o")
    subprocess.run([*args, *flags, "-g", "-c", source, "-o", obj], check=True)
    if mode != "avx" or " avx2 " in Path("/proc/cpuinfo").read_text():
        exe = obj.with_suffix("")
        subprocess.run([cxx, "-no-pie", source.with_suffix(".cpp"), obj, "-o", exe], check=True)
        subprocess.run([exe], check=True)
    # Only arithmetic has already quieted a possible signaling NaN.
    if mode in ("speed", "sse", "avx"):
        area = body(code, "magnitude")
        assert "cvtss2sd" not in area and "cvtsd2ss" not in area, area
        assert "cvtss2sd" in body(code, "raw_magnitude")
    if mode == "strict":
        assert "cvtss2sd" in body(code, "magnitude")
        assert not re.search(r"\bv?m(?:in|ax)[sp][sd]\b", code), code
        continue
    prefix = "v" if mode == "avx" else ""
    for name, suffix in (("f32", "s"), ("f64", "d")):
        for func, op in (("lesser", "min"), ("greater", "max"), ("reversed", "max")):
            asm = body(code, f"{func}_{name}")
            assert f"\t{prefix}{op}s{suffix}\t" in asm, asm
        assert "max" not in body(code, f"tied_{name}")
        if mode == "speed":
            for func, op in (("read_low", "min"), ("read_high", "max")):
                asm = body(code, f"{func}_{name}")
                assert f"\t{op}s{suffix}\t" in asm, asm
        elif mode != "size":
            for func, op in (("low", "min"), ("high", "max")):
                asm = body(code, f"{func}_{name}")
                assert f"\t{prefix}{op}p{suffix}\t" in asm, asm

for flag in ("-fno-compare-select-fusion", "-fno-if-conversion", "-fif-conversion-limit=0"):
    code = subprocess.check_output([*args, "-O2", flag, "-S", source, "-o", "-"], text=True)
    assert not re.search(r"\b(?:min|max)s[sd]\b", code), flag
