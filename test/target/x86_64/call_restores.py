# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check that an expensive restore falls back to the ordinary split."""
import os
from pathlib import Path
import re
import subprocess
import sys

cc, cxx, output = sys.argv[1:]
tests = Path(__file__).resolve().parents[2]
source = tests / "middle/call_restores.x"
directory = Path(output)
directory.mkdir(exist_ok=True)
model = directory / "slow.xm"
model.write_text('''cpu "slow-restore" {
    architecture = "x86-64";
    inherits = "generic";
    instruction "leaq" { latency = 9; }
    instruction "movabsq" { issue = 10; }
}
''')
for flags in ([], ["-fno-rematerialize"], ["--model=" + str(model), "-mtune=slow-restore"]):
    cmd = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-O2",
           "-fcheck-machine-writes", "-fno-eval-calls", *flags, source]
    asm = subprocess.check_output([*cmd, "-S", "-o", "-"], text=True)
    for name, recipe in (("read_cells", "leaq"), ("sum", "movabsq")):
        after = re.search(r"\bcall\s+" + name + r".*\n\s*(\w+)", asm)
        assert after and after[1] == ("movq" if flags else recipe), asm
    obj, exe = directory / "test.o", directory / "test"
    subprocess.run([*cmd, "-c", "-o", obj], check=True)
    subprocess.run([cxx, "-DCROSS_ENTRY=test_entry", tests / "support/native_entry.cpp",
                    obj, "-o", exe], check=True)
    subprocess.run([exe], check=True)

# The loop's PHIs can use volatile colors that a private leaf never
# writes. Respect both its declared effect and DIV's implicit high half.
for flags in ([], ["-fno-ipa-ra"], ["-fno-register-allocation"],
              ["-fno-register-allocation", "-fno-peephole2"]):
    cmd = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-O2",
           "-fcheck-machine-writes", "-fno-eval-calls", "-DCHECK_CLOBBER", *flags, source]
    result = subprocess.run([*cmd, "--print-call-interfaces", "-S", "-o", "-"],
                            text=True, capture_output=True, check=True)
    if not flags:
        kept = re.search(r"_quotient\tprivate.*kept=(.*)", result.stderr)[1].split(",")
        assert "r10" in kept and not {"rdx", "r9", "rax", "r11"}.intersection(kept), kept
        assert "divq" in result.stdout
        for name in ("adjust", "advance"):
            kept = re.search(r"_" + name + r"\tprivate.*kept=(.*)", result.stderr)[1].split(",")
            assert "r10" in kept and not {"rdx", "r9", "rax", "r11"}.intersection(kept), kept
        for name in ("left_step", "right_step"):
            kept = re.search(r"_" + name + r"\tprivate.*kept=(.*)", result.stderr)[1].split(",")
            assert not {"rcx", "rdx", "r8", "r9", "r10"}.intersection(kept), kept
        assert re.search(r"_callback\tprivate.*kept=-", result.stderr)
        assert "_divide\tfixed\treason=address-taken" in result.stderr
        # A cache hit must publish the same effect before the next layer.
        exports = directory / "exports.txt"
        exports.write_text("chain\ncycles\n")
        group = [*cmd, "-fwhole-program", "-ffunction-sections", "-fwhole-program-exports=" + str(exports),
                 "--print-call-interfaces", "-S", "-o", "-"]
        reference = subprocess.run(group, capture_output=True, check=True)
        assert b"_advance" in reference.stdout
        stats = directory / "stats"
        for jobs in (4, 1):
            stats.write_text("")
            replay = subprocess.run([*group, "-j" + str(jobs), "-fincremental-cache=" + str(directory / "cache")],
                                    capture_output=True, check=True,
                                    env={**os.environ, "CROSS_INCREMENTAL_CACHE_STATS": str(stats)})
            assert replay.stdout == reference.stdout and replay.stderr == reference.stderr, replay.stderr
            if jobs == 1 and Path("/proc/self/exe").is_file():
                hits, misses, _ = map(int, stats.read_text().split())
                assert hits and not misses
    if "-fno-register-allocation" in flags:
        body = result.stdout.split("\nbytes:\n")[1].split("\n.size ")[0]
        reloads = re.findall(r"movq\s+(-?\d+\(%rsp\)), %rax\s+movzbl\s+[356]\(%rax\)", body)
        assert len(reloads) == (3 if "-fno-peephole2" in flags else 2), body
        assert len(set(reloads)) == 1, body
    subprocess.run([*cmd, "-c", "-o", obj], check=True)
    subprocess.run([cxx, "-DCROSS_ENTRY=test_entry", tests / "support/native_entry.cpp",
                    obj, "-o", exe], check=True)
    subprocess.run([exe], check=True)

# Choose a cold call split over three fresh saves, unless moves are
# expensive. Unwind information still describes the ordinary frame.
model.write_text('''cpu "slow-move" {
    architecture = "x86-64";
    inherits = "generic";
    instruction "movq" { issue = 30; }
}
cpu "slow-save" {
    architecture = "x86-64";
    inherits = "generic";
    instruction "pushq" { issue = 40; }
}
''')
for flags in ([], ["-fno-shrink-wrap-separate"], ["-fasynchronous-unwind-tables"],
              ["-fno-ipa-ra"], ["--model=" + str(model), "-mtune=slow-save"],
              ["--model=" + str(model), "-mtune=slow-move"]):
    cmd = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-O2",
           "-fcheck-machine-writes", "-fno-eval-calls", *flags, source]
    result = subprocess.run([*cmd, "--print-call-interfaces", "-S", "-o", "-"],
                            text=True, capture_output=True, check=True)
    body = result.stdout.split("\ninfrequent:\n")[1].split("\n.size ")[0]
    # An early sibling exit leaves some volatile colors alone. Protect
    # them only around the slow ordinary call, and report them upstream.
    guarded = re.search(r"_guarded:\n(.*?)\n\.size ", result.stdout, re.S)[1]
    kept = re.search(r"_guarded\tprivate.*kept=(.*)", result.stderr)
    if not flags or "-mtune=slow-move" in flags:
        assert kept and kept[1] != "-", result.stderr
        assert guarded.index("jmp") < guarded.index("pushq") < guarded.index("call"), guarded
        assert guarded.count("pushq") == guarded.count("popq") == len(kept[1].split(",")), guarded
    else:
        assert not kept or kept[1] == "-", result.stderr
        assert "pushq" not in guarded, guarded
    if "-fasynchronous-unwind-tables" in flags:
        assert ".cfi_startproc" in guarded and ".cfi_endproc" in guarded, guarded
    if "-fno-shrink-wrap-separate" not in flags and "-mtune=slow-move" not in flags:
        assert "pushq" not in body and body.count("(%rsp)") >= 6, body
    else:
        assert body.count("pushq") == body.count("popq") == 3, body
    subprocess.run([*cmd, "-c", "-o", obj], check=True)
    subprocess.run([cxx, "-DCROSS_ENTRY=test_entry", tests / "support/native_entry.cpp",
                    obj, "-o", exe], check=True)
    subprocess.run([exe], check=True)

# Moving a non-SIB address above the test costs two instructions.
# A more expensive branch can hide both issue slots.
model.write_text('''cpu "slow-jump" {
    architecture = "x86-64";
    inherits = "generic";
    instruction "jne" { issue = 6; }
}
''')
for flags in ([], ["--model=" + str(model), "-mtune=slow-jump"],
              ["--model=" + str(model), "-mtune=slow-jump", "-fno-schedule-insns2"]):
    cmd = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-O3", "-fno-if-conversion",
           "-fcheck-machine-writes", "-fno-eval-calls", *flags, source]
    asm = subprocess.check_output([*cmd, "-S", "-o", "-"], text=True)
    # A speculative literal would break the load and branch fold.
    test = asm.split("\nconstant:\n")[1].split("\n.size ")[0]
    assert "cmpb\t$0, 0(%rdi)" in test and test.index("jne") < test.index("$42"), test
    body = asm.split("\nwalk:\n")[1].split("\n.size ")[0]
    assert body.count("leaq") == 2 and (body.index("leaq") < body.index("je")) == (len(flags) == 2), body
    subprocess.run([*cmd, "-c", "-o", obj], check=True)
    subprocess.run([cxx, "-DCROSS_ENTRY=test_entry", tests / "support/native_entry.cpp",
                    obj, "-o", exe], check=True)
    subprocess.run([exe], check=True)
