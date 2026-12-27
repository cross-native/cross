#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Boot the same Cross program on GameCube and across both Wii memories."""
import os
import re
import struct
import subprocess
import sys
import tempfile
import threading
from pathlib import Path

cc, assembler, linker, directory, dolphin = sys.argv[1:]
root = Path(__file__).parent


def boot(image):
    with tempfile.TemporaryDirectory() as user:
        config = Path(user) / "Config"
        config.mkdir()
        (config / "Logger.ini").write_text(
            "[Logs]\nOSREPORT = True\n[Options]\nVerbosity = 3\nWriteToConsole = True\nWriteToFile = False\n")
        (config / "Dolphin.ini").write_text(
            "[Core]\nCPUCore = 0\nCPUThread = False\nSkipIPL = True\nGFXBackend = Null\nEmulationSpeed = 0\n"
            "SlotA = 255\nSlotB = 255\nSIDevice0 = 0\nSIDevice1 = 0\nSIDevice2 = 0\nSIDevice3 = 0\n"
            "[DSP]\nBackend = No Audio Output\n[Analytics]\nPermissionAsked = True\nEnabled = False\n"
            "[Interface]\nUsePanicHandlers = False\n")
        with subprocess.Popen([dolphin, "-u", user, "-p", "headless", "-v", "Null", "-e", image],
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace",
                              env={**os.environ, "HOME": user, "XDG_RUNTIME_DIR": user}) as emulator:
            timer = threading.Timer(20, emulator.kill)
            timer.start()
            lines = []
            try:
                for line in emulator.stdout:
                    report = re.search(r"OSREPORT[^:]*\]:\s*(.*)", line)
                    if report:
                        lines.append(report[1].strip())
                        if lines[-1] == "DONE":
                            break
            finally:
                timer.cancel()
                emulator.kill()
            assert lines == ["OK", "DONE"], (image, lines)


for profile in ("gamecube", "wii"):
    work = Path(directory) / profile
    work.mkdir(parents=True, exist_ok=True)
    start = work / "start.s"
    text = (root / "start.s").read_text()
    layout = []
    if profile == "wii":
        # Dolphin recognizes Wii programs by the HID4 write.
        text += "\n        mtspr 1011,%r0\n"
        layout = ["-T", root / "wii.ld"]
    start.write_text(text)
    target = "-mprofile=" + profile
    subprocess.run([assembler, target, start, "-o", work / "start.o"], check=True)
    flags = [cc, target, "-O2", "-fcheck-machine-writes"]
    for name in ("main", "data"):
        subprocess.run([*flags, "-c", root / (name + ".x"), "-o", work / (name + ".o")], check=True)
    def compile_program(name, *extra):
        args = [*flags, *extra, root / (name + ".x")]
        subprocess.run([*args, "-c", "-o", work / (name + ".o")], check=True)
        return subprocess.check_output([*args, "-S", "-o", "-"], text=True)

    inverse = compile_program("inverse", "-ffast-math")
    assert "ps_rsqrte " in inverse and "frsqrte " in inverse and "fdiv" not in inverse
    pairs = compile_program("paired", "-ffp-contract=fast")
    assert "ps_merge00" not in pairs.split("duplicate:")[1].split(".size")[0]
    loops = compile_program("loops", "-O3", "-ffp-contract=off")
    model = work / "scaled.xm"
    model.write_text(f'''profile "scaled" {{
        inherits = "{profile}";
        known_registers = ["gqr0=0", "gqr1=0x02060206", "gqr2=0x40004", "gqr3=0x50005",
                           "gqr4=0x60006", "gqr5=0x70007"];
    }}''')
    convert = compile_program("convert", "-O3", f"--model={model}", "-mprofile=scaled")
    for gqr in (2, 3, 4, 5):
        for op in ("l", "st"):
            assert re.search(rf"psq_{op}u?x? .*?,0,{gqr}\n", convert), (op, gqr)
    for op in ("l", "st"):
        assert re.search(rf"psq_{op} .*?,1,1\n", convert), op
    assert "ps_add " in loops.split(".size update")[0]
    product = loops.split("complex_product:")[1].split(".size")[0]
    # Two lane products give both terms of each component. Select the
    # difference in lane zero and the sum in lane one before the store.
    for op in ("ps_muls0", "ps_muls1", "ps_merge01", "psq_st"):
        assert op + " " in product, op
    for name in ("ordered", "total"):
        assert "ps_sum0 " in loops.split(name + ":")[1].split(".size")[0], name
    assert "fsel " in loops.split("sign_choice:")[1].split(".size")[0]
    assert "ps_sel " in loops.split("signs:")[1].split(".size")[0]
    for op in ("add", "sub", "mul", "div", "neg", "madd", "msub", "nmadd", "nmsub", "muls0", "muls1",
               "madds0", "madds1", "merge11"):
        assert "ps_" + op + " " in pairs, op
    for op in ("psq_l", "psq_st", "psq_lx", "psq_stx"):
        assert op + " " in pairs, op
    assembly = subprocess.check_output([*flags, "-S", root / "main.x", "-o", "-"], text=True)
    for part in ("bctr", "stwcx.", "selector@sda21", "counter@sda21", "extra@sda21", "factor@sda21"):
        assert part in assembly, part
    image = work / "boot.dol"
    subprocess.run([linker, "--oformat=dol", *layout, work / "start.o", work / "main.o", work / "data.o",
                    work / "paired.o", work / "loops.o", work / "convert.o", work / "inverse.o", "-o", image], check=True)
    blob = image.read_bytes()
    header = struct.unpack_from(">64I", blob)
    assert header[56] == header[18] == 0x80003100 and not any(header[57:])
    assert header[19] == (0x90000000 if profile == "wii" else 0)
    assert header[25] and header[55] >= 68
    position = 256
    for offset, address, size in zip(header[:18], header[18:36], header[36:54]):
        if not size:
            assert not offset and not address
            continue
        assert offset == position and (address | size) % 32 == 0
        assert address + size <= header[54] or address >= header[54] + header[55]
        position += size
    assert position == len(blob)
    if dolphin:
        boot(image)

# Without paired singles or a usable GQR the same source uses scalar lanes.
for prop in ('m.arch = "750";', 'known_registers = ["gqr0=4"];'):
    model = work / "missing.xm"
    model.write_text('profile "missing" { inherits = "gamecube"; ' + prop + ' }\n')
    fallback = subprocess.run([cc, f"--model={model}", "-mprofile=missing", "-S", "-fcheck-machine-writes",
                               root / "paired.x", "-o", "-"], capture_output=True, text=True, check=True)
    assert not any(op in fallback.stdout for op in ("psq_", "ps_add", "ps_mul", "ps_merge"))

for abi in ("sysv_ppc", "eabi_ppc"):
    bad = subprocess.run([cc, target, "-mabi=" + abi, "-S", root / "paired.x", "-o", os.devnull],
                         capture_output=True, text=True)
    assert bad.returncode and "cannot place" in bad.stderr, bad.stderr
