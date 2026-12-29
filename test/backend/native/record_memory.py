# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise by-value records with caller-provided result storage."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

cc, assembler, linker, arch = sys.argv[1:]
here = Path(__file__).parent
target, abi, cpu, start, load = {
    "aarch64": ("aarch64-linux-gnu", "aapcs64", "cortex-a57",
                "bl record_memory_entry\nmov x8,#93\nsvc #0", r"ld\w+ "),
    "arm": ("armv7-linux-gnueabihf", "aapcs_vfp", "cortex-a9",
            "bl record_memory_entry\nmov r7,#1\nsvc #0", r"(?:v?ld\w+|pop) "),
    "powerpc": ("powerpc-linux-gnu", "sysv_ppc", "750",
                "stwu %r1,-16(%r1)\nbl record_memory_entry\nli %r0,1\nsc", r"l[wfhmb]\w+ "),
}[arch]
flags = ["-target", target, "-mabi=" + abi, "-fcheck-machine-writes"]


def body(text, name):
    return re.search(rf"^{name}:\n(.*?)^\.size {name}\b", text, re.M | re.S)[1]


if arch == "aarch64":
    # A separate result bank requires the pointer back in x12. The
    # argument rule leaves the by-value copy to its recipient.
    custom = ["-target", target, "-mabi=relocated", "--model=" + str(here / "record_memory.xm")]
    text = subprocess.check_output([cc, *custom, "-O2", "-fcheck-machine-writes", "-S",
                                    here / "record_boundaries_codegen.x", "-o", "-"], text=True)
    assert re.search(r"\bmov x12, x10\b", body(text, "named"))
    assert not re.search(r"\t(?:ldr|str|ldp|stp) [qwd]", body(text, "pass_pointer"))

    # The callee alone may return the pointer. The reverse direction
    # must synthesize that return after the call.
    source = Path("mixed.x")
    source.write_text("""// SPDX-License-Identifier: GPL-3.0-or-later
struct big { u32 v[16]; };
global struct big extra();
global struct big inspect(u32 *seed);
[[abi("aapcs64")]] global struct big plain();
[[abi("aapcs64")]] global struct big discard() { return extra(); }
global struct big require_address() { return plain(); }
global struct big keep_frame(u32 seed) { return inspect(&seed); }
""")
    text = subprocess.check_output([cc, *custom, "-O2", "-fcheck-machine-writes", "-S",
                                    source, "-o", "-"], text=True)
    assert re.search(r"\tb extra\b", body(text, "discard"))
    assert re.search(r"\tbl plain\b", body(text, "require_address"))
    assert re.search(r"\tbl inspect\b", body(text, "keep_frame"))

for level in ("-O2", "-Os"):
    text = subprocess.check_output([cc, *flags, level, "-S", here / "record_boundaries_codegen.x",
                                    "-o", "-"], text=True)
    relay = body(text, "relay")
    assert re.search(r"\tb make\b", relay), (level, relay)
    disabled = subprocess.check_output([cc, *flags, level, "-fno-optimize-sibling-calls", "-S",
                                        here / "record_boundaries_codegen.x", "-o", "-"], text=True)
    # A regular call may save the link and the incoming pointer, but
    # still passes the address without transferring the record.
    call = body(disabled, "relay")
    assert re.search(r"\tbl make\b", call) and len(re.findall(r"\t" + load, call)) <= 3, (level, call)
    # A local built in the result object needs no reload from the frame.
    named = body(text, "named")
    assert not re.search(r"\t" + load, named), (level, named)

if arch == "arm":
    # A point at offset four is only word-aligned. Its two fields
    # can travel together in d0, except for distinct volatile stores.
    for extra in ([], ["-mthumb"]):
        text = subprocess.check_output([cc, *flags, *extra, "-O2", "-S", here / "record_memory.x",
                                        "-o", "-"], text=True)
        assert "vldr d0," in body(text, "load_point")
        assert "vstr d0," in body(text, "store_point")
        assert body(text, "store_fields").count("vstr s") == 2

emulator = "qemu-" + ("ppc" if arch == "powerpc" else arch)
qemu = shutil.which(emulator) or shutil.which(emulator + "-static")
if not qemu:
    sys.exit(77)
Path("entry.s").write_text(".text\n.globl _start\n_start:\n" + start + "\n")
subprocess.run([assembler, "-target", target, "entry.s", "-o", "entry.o"], check=True)
for level in ("-O0", "-O2", "-Os"):
    subprocess.run([cc, *flags, level, "-c", here / "record_memory.x", "-o", "unit.o"], check=True)
    subprocess.run([linker, "entry.o", "unit.o", "-o", "program"], check=True)
    status = subprocess.run([qemu, "-cpu", cpu, "./program"], timeout=30).returncode
    assert status == 1, (level, status)
