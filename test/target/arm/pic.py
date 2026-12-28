# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""ARM ELF PIC, PC-relative pools and TLS in all three instruction sets."""
from pathlib import Path
import shutil
import subprocess
import sys

cc, work = sys.argv[1:]
work = Path(work)
work.mkdir(exist_ok=True, parents=True)
readelf = shutil.which("readelf") or shutil.which("llvm-readelf")
if not readelf:
    sys.exit(77)
source = work / "pic.x"
source.write_text("""
global i32 published = 3;
static volatile i32 local = 5;
i32 imported;
i32 call(i32 a);
global i32 use(i32 a) { return local + imported + published + call(a); }
[[thread_local]] global i32 first = 11;
[[thread_local, tls_model("global-dynamic")]] global i32 second = 17;
[[thread_local, tls_model("local-dynamic")]] global i32 third = 23;
global i32 sum(i32 a) { return a + first + second + third; }
""")
for arch, state in [("armv7", "-marm"), ("armv7", "-mthumb"), ("armv6k", "-mthumb")]:
    for mode in ["-fPIC", "-fpic", "-fPIE"]:
        obj = work / (arch + state + mode + ".o")
        subprocess.run([cc, "-target", arch + "-none-eabi", state, mode, "-mtls-dialect=gnu2",
                        "-O2", "-ffixed-r4", "-ffixed-r5", "-fcheck-machine-writes",
                        "-c", source, "-o", obj], check=True)
        rel = subprocess.check_output([readelf, "-Wr", obj], text=True)
        code = rel.split(".rel.text", 1)[1].split("Relocation section", 1)[0]
        assert "R_ARM_ABS32" not in code and "R_ARM_GOT_PREL" in code
        assert ("R_ARM_TLS_LE32" if mode == "-fPIE" else "R_ARM_TLS_IE32") in code
        assert code.count("R_ARM_TLS_GOTDESC") == 2
        # The REL field holds the PC adjustment, so the nonzero TLS
        # offset must remain on the local symbol.
        assert ".Lcross.tls." in code
        call = "R_ARM_TLS_CALL" if state == "-marm" else "R_ARM_THM_TLS_CALL"
        assert code.count(call) == 2
bad = subprocess.run([cc, "-target", "armv5te-none-eabi", "-S", source, "-o", work / "bad.s"],
                     capture_output=True, text=True)
assert bad.returncode and "ARMv6K" in bad.stderr
