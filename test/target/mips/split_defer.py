# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check loop exits, conditional arguments and the size restriction."""
import re
import subprocess
import sys

cc, source, output = sys.argv[1:]


def dump(abi, level, enabled):
    flag = "-fmachine-dce" if enabled else "-fno-machine-dce"
    run = subprocess.run([cc, "-target", "mips-unknown-elf", "-march=vr4300",
                          "-mabi=" + abi, "-S", level, "-fno-eval-calls", flag,
                          "--print-machine-after=materialize-call-splits",
                          source, "-o", output], text=True, stderr=subprocess.PIPE, check=True)
    return run.stderr


def arguments(ir, moved):
    body = ir.split("function forward\n")[1].split("# Machine IR")[0]
    blocks = re.split(r"^bb\d+ ", body, flags=re.M)[1:]
    before, = [b for b in blocks if "call @change" in b]
    after, = [b for b in blocks if "call @take" in b]
    load = "mips.load.signed slot"
    assert body.count(load) >= 1, body
    assert body.count(load) == (after if moved else before).count(load), body


for abi in ("o32", "x32"):
    for level in ("-Os", "-Oz"):
        arguments(dump(abi, level, True), False)
    for enabled in (False, True):
        ir = dump(abi, "-O2", enabled)
        arguments(ir, enabled)
        for name in ("finish", "exit_read"):
            body = ir.split("function " + name + "\n")[1].split("# Machine IR")[0]
            blocks = re.split(r"^bb\d+ ", body, flags=re.M)[1:]
            slot, = re.findall(r"mips\.store (slot\d+):i32,", body)
            load = "mips.load.signed " + slot + ":i32 "
            calls = [b for b in blocks if "call @change" in b]
            assert len(calls) == (2 if name == "finish" else 1), body
            if name == "finish":
                assert "live-across(" in calls[0], body
                assert (load in calls[0]) == (not enabled), body
                assert load in calls[-1].split("call @change")[1], body
            else:
                # Either way the loop leaves the value in its home.
                assert ("live-across(" in calls[0]) == enabled, body
                assert body.count(load) == 1, body
                assert any(load in b and "return " in b for b in blocks), body
