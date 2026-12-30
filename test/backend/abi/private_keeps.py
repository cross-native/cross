# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check the private calls, then the enclosing ABI's nonvolatile registers."""
from pathlib import Path
import subprocess
import sys

cc, cxx, abi, output = sys.argv[1:]
src = Path(__file__).parent
canary = src.parent / "native/shrink_wrap/canary.s"
flags = ["-DCHECK_MS"] if abi == "ms_abi" else []
variants = [([], flags), (["-fno-private-abi"], flags), (["-fno-ipa-ra"], flags)]
if abi == "sysv_abi":
    variants.append((["-ffixed-r11d", "-ffixed-xmm5"], ["-DCHECK_FIXED"]))
for extra, defines in variants:
    result = subprocess.run(
        [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=" + abi, "-O2",
         "-fcheck-machine-writes", "--print-call-interfaces", *defines, *extra,
         "-c", src / "private_keeps.x", "-o", output + ".o"],
        check=True, stderr=subprocess.PIPE, text=True)
    if not extra:
        assert "callback\tfixed\treason=address-taken" in result.stderr, result.stderr
        row = next(line for line in result.stderr.splitlines() if "\trotate_values\t" in line)
        assert "\tprivate\t" in row, row
        if abi != "ms_abi":
            # Only the second loop carries three floating values.
            kept = row.split("kept=")[1].split(",")
            assert [r for r in kept if r.startswith("xmm")] == ["xmm6", "xmm7", "xmm8"], row
            # The eighth pointer consumes RDI. The ten-pointer call
            # also consumes RSI and still needs a stack cell.
            assert "rsi" in kept and "rdi" not in kept, row
            weighted = next(line for line in result.stderr.splitlines() if "_weighted\t" in line)
            assert "rsi" not in weighted and "rdi" not in weighted, weighted
            busy = next(line for line in result.stderr.splitlines() if "_busy\t" in line)
            assert "rsi" in busy and "rdi" not in busy and "xmm" not in busy, busy
            leaf = next(line for line in result.stderr.splitlines() if "\tread_key\t" in line)
            assert "rsi" in leaf and "rdi" in leaf and "xmm15" in leaf, leaf
            # Eight values live across the call. The body can keep four
            # beside its own twelve.
            blend = next(line for line in result.stderr.splitlines() if "\tblend\t" in line)
            kept = blend.split("kept=")[1].split(",")
            assert [r for r in kept if r.startswith("xmm")] == ["xmm6", "xmm7", "xmm8", "xmm9"], blend
    subprocess.run([cxx, "-no-pie", *defines, src / "private_keeps.cpp", canary,
                    output + ".o", "-o", output], check=True)
    subprocess.run([output], check=True)
