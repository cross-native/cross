# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Round-trip a versioned ELF32 DSO through the linker."""
from pathlib import Path
import shutil
import subprocess
import sys

cc, ld, arch, directory = sys.argv[1:]
work = Path(directory)
work.mkdir(exist_ok=True, parents=True)
readelf = shutil.which("readelf") or shutil.which("llvm-readelf")
if not readelf:
    sys.exit(77)


def run(*cmd):
    return subprocess.check_output(cmd, cwd=work, text=True)


def inspect(image):
    text = run(readelf, "-W", "-d", "-l", "-r", "-V", image)
    assert "TEXTREL" not in text
    return text


def compile_unit(name, mode, code):
    (work / (name + ".x")).write_text(code)
    run(cc, *flags, mode, "-O2", "-c", name + ".x", "-o", name + ".o")


(work / "exports").write_text("LIB_1 { global: data; compute; local: *; };")
for flags in [["-target", "armv7-unknown-linux-gnueabihf", state] for state in ["-marm", "-mthumb"]]:
    compile_unit("lib", "-fPIC", """
global i32 data = 6;
[[thread_local]] global i32 count = 2;
[[thread_local, tls_model("global-dynamic")]] global i32 extra = 1;
i32 adjust(i32 a);
global i32 compute(i32 a) { return adjust(a) + count + data + extra; }
""")
    run(ld, "-shared", "--version-script=exports", "-soname", "libx.so", "lib.o", "-o", "libx.so")
    lib = inspect("libx.so")
    assert "LIB_1" in lib and "INTERP" not in lib
    for kind in ["R_ARM_JUMP_SLOT", "R_ARM_GLOB_DAT", "R_ARM_TLS_DESC", "R_ARM_TLS_TPOFF32"]:
        assert kind in lib
    compile_unit("main", "-fPIE", """
i32 compute(i32 a);
i32 data;
global i32 adjust(i32 a) { return a + data; }
global i32 _start() { return compute(1); }
""")
    run(ld, "-pie", "-z", "now", "main.o", "libx.so", "-o", "pie")
    image = inspect("pie")
    assert "ld-linux-armhf.so.3" in image
    assert "INTERP" in image and "libx.so" in image and "LIB_1" in image and "BIND_NOW" in image
    compile_unit("local", "-fPIE", """
global i32 number = 42;
global i32 *const pointer = &number;
global i32 _start() { return *pointer; }
""")
    run(ld, "-pie", "local.o", "-o", "local")
    image = inspect("local")
    assert "INTERP" not in image and "R_ARM_RELATIVE" in image

    if arch == "arm":
        compile_unit("plain", "-fno-pic", """
i32 data;
i32 compute(i32 a);
global i32 adjust(i32 a) { return a + data; }
global i32 _start() { return compute(data); }
""")
        run(ld, "plain.o", "libx.so", "-o", "plain")
        assert "R_ARM_COPY" in inspect("plain")
