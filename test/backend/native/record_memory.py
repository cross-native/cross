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

for level in ("-O2", "-Os"):
    text = subprocess.check_output([cc, *flags, level, "-S", here / "record_boundaries_codegen.x",
                                    "-o", "-"], text=True)
    # The forwarding function may save the link and the incoming
    # pointer, but never transfers the record itself.
    relay = body(text, "relay")
    assert len(re.findall(r"\t" + load, relay)) <= 3, (level, relay)
    # A local built in the result object needs no reload from the frame.
    named = body(text, "named")
    assert not re.search(r"\t" + load, named), (level, named)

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
