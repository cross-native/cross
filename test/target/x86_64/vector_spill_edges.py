# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

from pathlib import Path
import re
import subprocess
import sys

cc, cxx, abi, arch, directory = sys.argv[1:]
fixture = Path(__file__).resolve().with_suffix(".x")
directory = Path(directory)
directory.mkdir(parents=True, exist_ok=True)
lanes = {"x86-64": 4, "x86-64-v3": 8, "x86-64-v4": 16}[arch]
required = {"x86-64": set(), "x86-64-v3": {"avx2", "bmi2", "fma"},
            "x86-64-v4": {"avx512f", "avx512bw", "avx512dq", "avx512vl", "avx512cd"}}[arch]
host = set(Path("/proc/cpuinfo").read_text().split())
for mode, flags in (("colored", []), ("spilled", ["-fno-register-allocation"])):
    args = [cc, "-O2", "-fcheck-machine-writes", "-fno-eval-calls", "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi",
            f"-march={arch}", f'-DTEST_ABI="{abi}"', f"-DLANES={lanes}", *flags]
    asm = directory / (mode + ".s")
    result = subprocess.run([*args, "-S", "--print-machine-after=final", fixture, "-o", asm],
                            check=True, capture_output=True, text=True)
    code = asm.read_text().split("\nvector_edges:\n")[1].split("\n.size vector_edges,")[0]
    if mode == "colored" and abi == "sysv_abi":
        def body(name):
            return asm.read_text().split("\n" + name + ":\n")[1].split("\n.size " + name + ",")[0]

        assert not re.search(r"\b[v]?mov|%rsp", body("vector_add")), arch
        if lanes > 4:
            # The ninth vector must reach a C callee on an aligned stack.
            assert re.search(r"\bandq\s+\$-" + str(lanes * 4) + r",", body("ninth_call")), arch
        if arch == "x86-64":
            assert re.search(r"\baddps\s+[^,]*\(", body("add_aligned"))
            for name in ("add_loose", "add_field"):
                assert not re.search(r"\baddps\s+[^,]*\(", body(name)), name
            assert not re.search(r"\b(?:subq|pushq)\s", body("wide_stack"))
            copies = re.findall(r"\bmov(\w+)\s+[^\n]*\(%rsp\)", body("vector_call"))
            assert copies == ["aps", "aps"], copies
    if arch == "x86-64-v3":
        assert re.search(r"\bvpandn\s", code), code
    if mode == "spilled" and lanes > 4:
        machine = result.stderr.split("function vector_edges\n")[1].split("\nfunction ")[0]
        homes = re.findall(rf"spill size {lanes*4} align (\d+) offset (-?\d+)(?: color \d+)? spill-for", machine)
        assert homes and all(int(a) == lanes*4 and int(o) % int(a) == 0 for a, o in homes), homes
        assert len({offset for _, offset in homes}) < len(homes), homes
    obj, exe = directory / (mode + ".o"), directory / mode
    subprocess.run([*args, "-c", fixture, "-o", obj], check=True)
    if required <= host:
        runner = fixture.parents[2] / "support/native_entry.cpp"
        subprocess.run([cxx, "-no-pie", "-DCROSS_ENTRY=test_entry", runner, obj, "-o", exe], check=True)
        subprocess.run([exe], check=True)
if abi == "sysv_abi":
    short = fixture.with_name("short_vectors.x")
    args = [cc, "-O2", "-fcheck-machine-writes", "-target", "x86_64-unknown-linux-gnu",
            "-mabi=sysv_abi", f"-march={arch}", short]
    text = subprocess.check_output([*args, "-S", "-o", "-"], text=True)
    assert "paddb" in text.split("\nsum_eight:\n")[1].split(".size")[0]
    assert "%rsp" not in text.split("\nfill_words:\n")[1].split(".size")[0]
    obj, exe = directory / "short.o", directory / "short"
    subprocess.run([*args, "-c", "-o", obj], check=True)
    if required <= host:
        subprocess.run([cxx, "-std=c++17", "-no-pie", short.with_suffix(".cpp"), obj, "-o", exe], check=True)
        subprocess.run([exe], check=True)
if not required <= host:
    sys.exit(77)
