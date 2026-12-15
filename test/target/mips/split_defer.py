# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check the split on the loop backedge and both kinds of exit."""
import re
import subprocess
import sys

cc, source, output = sys.argv[1:]
for abi in ("o32", "x32"):
    for enabled in (False, True):
        flag = "-fmachine-dce" if enabled else "-fno-machine-dce"
        run = subprocess.run([cc, "-target", "mips-unknown-elf", "-march=vr4300",
                              "-mabi=" + abi, "-S", "-O2", "-fno-eval-calls", flag,
                              "--print-machine-after=materialize-call-splits",
                              source, "-o", output], text=True, stderr=subprocess.PIPE, check=True)
        for name in ("finish", "exit_read"):
            body = run.stderr.split("function " + name + "\n")[1].split("# Machine IR")[0]
            blocks = re.split(r"^bb\d+ ", body, flags=re.M)[1:]
            slot, = re.findall(r"mips\.store (slot\d+):i32,", body)
            load = "mips.load.signed " + slot + ":i32 "
            calls = [b for b in blocks if "call @change" in b]
            assert len(calls) == (2 if name == "finish" else 1), body
            assert "live-across(" in calls[0], body
            assert (load in calls[0]) == (not enabled), body
            if name == "finish":
                assert load in calls[-1].split("call @change")[1], body
            else:
                assert body.count(load) == 1, body
                assert any(load in b and "return " in b for b in blocks) == enabled, body
